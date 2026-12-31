// SPDX-License-Identifier: GPL-2.0-or-later
//! A DOS app in real mode: a 16-bit MZ program (its own, or packed by PKLITE 1.12), and the Miles sound drivers
//! (AIL 2, `*.ADV`) it loads and far-calls, which the recipe names. The runtime is rt/dos/real.c, the C's helpers rt/dos/real.h.
//!
//! A function here is what a call, a far pointer or a driver's table enters, by its CS and IP. What makes real-mode
//! code different is that it returns where it likes: it pops return addresses, returns far from near calls, chains
//! interrupt vectors. So a lifted function says where the guest goes on when it ends (CS, and `d16_ip`), and a call
//! looks: when that is its own next instruction it goes on there, else it ends too, and so on up to the runtime's loop,
//! which enters the code at that address. The C stack only remembers, it decides nothing: any address after a call can
//! be entered (`c->resume`). The arithmetic and most instructions are the 32-bit emitter's (main.rs), which knows
//! 16-bit addressing; the stack, the segments, strings and every jump are here.
use super::*;

/// The paragraph the program is loaded at (rt/dos/real.h says the same): its PSP is the 16 before it.
pub const LOAD: u32 = 0x110;

thread_local! {
    /// The linear base of the code being emitted, when it is known (the program's: CS is a constant); a driver is where
    /// the program loaded it, so its code reads CS's base
    static CODE: std::cell::Cell<Option<u32>> = const { std::cell::Cell::new(None) };
}

pub fn is_mz16(d: &[u8]) -> bool {
    if d.len() < 0x40 || !d.starts_with(b"MZ") || dos::le_start(d).is_some() { return false; }
    // (another format's header behind the stub: PE, NE, LE, LX)
    let o = u32::from_le_bytes(d[0x3C..0x40].try_into().unwrap()) as usize;
    let relocs = u16::from_le_bytes([d[0x18], d[0x19]]);
    // (Windows looks for a PE header whatever the relocations' place says; the others' loaders look at it)
    d.get(o..o + 4) != Some(b"PE\0\0") && !(relocs >= 0x40 && d.get(o..o + 2).is_some_and(|s| matches!(s, b"PE" | b"NE" | b"LE" | b"LX")))
}

/// The program in memory: its image at LOAD, relocated, where it starts and its stack (paragraphs from LOAD)
struct Program { image: Vec<u8>, relocs: BTreeSet<u32>, cs: u16, ip: u16, ss: u16, sp: u16 }

fn w(d: &[u8], at: usize) -> Result<u16, String> { d.get(at..at + 2).map(|b| u16::from_le_bytes([b[0], b[1]])).ok_or_else(|| "the file ends early".into()) }

fn load(d: &[u8]) -> Result<Program, String> {
    let (last, pages, nrel, hdr) = (w(d, 2)? as usize, w(d, 4)? as usize, w(d, 6)? as usize, w(d, 8)? as usize * 16);
    let end = (pages * 512 - if last != 0 { 512 - last } else { 0 }).min(d.len());
    let body = d.get(hdr..end).ok_or("the MZ header's sizes are not the file's")?;
    if d.get(0x1E..0x24) == Some(b"PKLITE") { return pklite(d, body); }
    let mut p = Program { image: body.to_vec(), relocs: BTreeSet::new(), ss: w(d, 0x0E)?, sp: w(d, 0x10)?, ip: w(d, 0x14)?, cs: w(d, 0x16)? };
    let mut list = Vec::new();   // (as DOS does: one named twice is moved twice)
    for k in 0..nrel {
        let at = w(d, 0x18)? as usize + 4 * k;
        list.push((u32::from(w(d, at + 2)?) << 4) + u32::from(w(d, at)?));
    }
    p.relocate(&list)?;
    Ok(p)
}
impl Program {
    fn relocate(&mut self, list: &[u32]) -> Result<(), String> {
        for &r in list {
            self.relocs.insert(r);
            let v = w(&self.image, r as usize)?.wrapping_add(LOAD as u16);
            self.image[r as usize..r as usize + 2].copy_from_slice(&v.to_le_bytes());
        }
        Ok(())
    }
}

/// PKLITE 1.12, "large" with its extra compression: what its stub does (rt/dos/real.c does the same at the start). The
/// stub's own tables turn codes into lengths and offsets: they are read from the file.
fn pklite(d: &[u8], body: &[u8]) -> Result<Program, String> {
    let (ver, kind) = (d[0x1C], d[0x1D]);
    if ver != 0x0C || kind & 0x30 != 0x30 { return Err(format!("packed by a PKLITE this lifter does not know ({kind:x}.{ver:02x}; 1.12 large with extra compression is)")); }
    let (tab, data) = (0x252, 0x290);   // (in the image: the tables, the packed bytes)
    let tables = body.get(tab..tab + 0x3E).ok_or("a PKLITE stub without its tables")?;
    let (len1, len2, len3, high) = (&tables[..11 + 2], &tables[11..], &tables[22..], &tables[38..]);
    struct In<'a> { b: &'a [u8], at: usize, bits: u16, left: u8 }
    impl In<'_> {
        fn byte(&mut self) -> Result<u8, String> { self.at += 1; self.b.get(self.at - 1).copied().ok_or_else(|| "the packed program ends early".into()) }
        fn word(&mut self) -> Result<u16, String> { Ok(u16::from(self.byte()?) | u16::from(self.byte()?) << 8) }
        // (the stub takes the next word as soon as the last bit of one is used)
        fn bit(&mut self) -> Result<usize, String> {
            let b = self.bits & 1; self.bits >>= 1; self.left -= 1;
            if self.left == 0 { self.bits = self.word()?; self.left = 16; }
            Ok(b as usize)
        }
    }
    let mut i = In { b: body, at: data, bits: 0, left: 16 };
    i.bits = i.word()?;
    let mut out: Vec<u8> = Vec::new();
    loop {
        if i.bit()? == 0 { let b = i.byte()? ^ i.left; out.push(b); continue; }
        let mut n = i.bit()?; n = n << 1 | i.bit()?;
        if n < 2 {
            n = n << 1 | i.bit()?;
            if n != 0 { n = n << 1 | i.bit()?; if n >= 5 { n = n << 1 | i.bit()?; } }
            if n <= 12 { n = len1[n] as usize; } else {
                n = (n & 3) << 1 | i.bit()?;
                if n >= 5 { n = n << 1 | i.bit()?; }
                if n <= 12 { n = len2[n] as usize; } else {
                    n = (n & 3) << 1 | i.bit()?;
                    if n >= 5 { n = n << 1 | i.bit()?; }
                    n = len3[n] as usize;
                }
                if n == 0x19 {
                    let more = i.byte()?;
                    if more == 0xFF { break; }
                    if more == 0xFE { continue; }   // (the stub moves its segments on: nothing here)
                    n += more as usize;
                }
            }
        }
        let mut hi = 0usize;
        if n != 2 && i.bit()? == 0 {
            hi = i.bit()?; hi = hi << 1 | i.bit()?; hi = hi << 1 | i.bit()?;
            let mut coded = hi < 2;
            for most in [8, 0x17] { if !coded { hi = hi << 1 | i.bit()?; coded = hi < most; } }
            hi = if coded { high[hi] as usize } else { (hi << 1 | i.bit()?) & 0xDF };
        }
        let back = hi << 8 | i.byte()? as usize;
        if back == 0 || back > out.len() { return Err("the packed program refers to before its start".into()); }
        for _ in 0..n { out.push(out[out.len() - back]); }
    }
    let (mut relocs, mut seg) = (Vec::new(), 0u32);
    loop {
        let n = i.word()?;
        if n == 0xFFFF { break; }
        if n == 0 { continue; }
        for _ in 0..n { relocs.push((seg << 4) + u32::from(i.word()?)); }
        seg += 0xFFF;
    }
    let (ss, sp, cs, ip) = (i.word()?, i.word()?, i.word()?, i.word()?);
    let mut p = Program { image: out, relocs: BTreeSet::new(), cs, ip, ss, sp };
    p.relocate(&relocs)?;
    Ok(p)
}

/// What is lifted: the program (unit 0), and each driver (its CS known only when it runs; its functions' offsets)
struct Unit { name: String, bytes: Vec<u8>, base: Option<u32>, seeds: Vec<u32>, head: usize }   // head: what tells a driver in memory from another (its name and table: past them it writes)
impl Unit {
    /// (the program's image starts at LOAD; a driver's code is its file)
    fn at(&self, cs: u32, ip: u32) -> Option<usize> {
        match self.base { Some(b) => ((cs << 4) + ip).checked_sub(b).map(|a| a as usize), None => Some(ip as usize) }.filter(|a| *a < self.bytes.len())
    }
    fn insn(&self, cs: u32, ip: u32) -> Option<(Instruction, iced_x86::ConstantOffsets)> {
        let a = self.at(cs, ip)?;
        let mut d = Decoder::with_ip(16, &self.bytes[a..(a + 16).min(self.bytes.len())], u64::from(ip), DecoderOptions::NONE);
        let i = d.decode();
        (!i.is_invalid() && ip as usize + i.len() <= 0x1_0000).then(|| (i, d.get_constant_offsets(&i)))
    }
}
/// A function's name and its key in the runtime's table: the unit, CS (0 in a driver), IP
fn key(u: usize, cs: u32, ip: u32) -> u64 { (u as u64) << 32 | u64::from(cs) << 16 | u64::from(ip) }

/// A driver as Miles' Audio Interface Library 2 has them: the offset of its table, a copyright, and the table: a
/// function's number and its offset, up to 0FFFFh
const HEAD: usize = 256;   // (rt/dos/real.h D16Unit)
fn miles_driver(d: &[u8]) -> Option<(Vec<u32>, usize)> {
    let at = w(d, 0).ok()? as usize;
    if !d.get(2..0x40)?.windows(12).any(|x| x == b"Miles Design") { return None; }
    let mut seeds = Vec::new();
    for k in 0..256 {
        if w(d, at + 4 * k).ok()? == 0xFFFF { return (!seeds.is_empty()).then_some((seeds, at + 4 * k + 2)); }
        seeds.push(u32::from(w(d, at + 4 * k + 2).ok()?));
    }
    None
}

/// Where a near or far direct jump or call goes (CS, IP)
fn target(i: &Instruction, cs: u32) -> Option<(u32, u32)> {
    match i.op0_kind() {
        OpKind::NearBranch16 => Some((cs, u32::from(i.near_branch16()))),
        OpKind::NearBranch32 => Some((cs, i.near_branch32() & 0xFFFF)),
        OpKind::FarBranch16 => Some((u32::from(i.far_branch_selector()), u32::from(i.far_branch16()))),
        _ => None,
    }
}
/// The program ends here: `mov ah,4Ch` (or `mov ax,4Cxxh`) before an int 21h, or int 20h
fn ends(i: &Instruction, before: Option<&Instruction>) -> bool {
    if i.mnemonic() != Mnemonic::Int { return false; }
    match i.immediate8() {
        0x20 => true,
        0x21 => before.is_some_and(|b| b.mnemonic() == Mnemonic::Mov && b.op0_kind() == OpKind::Register && match b.op0_register() {
            Register::AH => is_imm(b.op1_kind()) && b.immediate(1) == 0x4C,
            Register::AX => is_imm(b.op1_kind()) && b.immediate(1) >> 8 == 0x4C,
            _ => false,
        }),
        _ => false,
    }
}
/// The code goes on to the next instruction (a call comes back to it)
fn goes_on(i: &Instruction) -> bool {
    !matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::IndirectBranch | FlowControl::Return)
}
/// What compiled or written code of the time does not have: met in a gap between functions, the gap is data. (Not int3:
/// Arena's checks end in one, `cmp eax,[x]; je ok; int3`)
fn unlikely(i: &Instruction, bytes: &[u8]) -> bool {
    use Mnemonic as M;
    matches!(i.mnemonic(), M::Arpl | M::Bound | M::Insb | M::Insw | M::Insd | M::Outsb | M::Outsw | M::Outsd | M::Aaa | M::Aas | M::Aam | M::Aad | M::Daa | M::Das | M::Into | M::Int1 | M::Hlt | M::Salc | M::Jo | M::Jno | M::Jp | M::Jnp)
        || (matches!(i.mnemonic(), M::In | M::Out) && is_imm(i.op_kind(if i.mnemonic() == M::In { 1 } else { 0 })) && !matches!(i.immediate(if i.mnemonic() == M::In { 1 } else { 0 }), 0x20 | 0x21 | 0x40..=0x43 | 0x60 | 0x61 | 0x64 | 0x70 | 0x71 | 0xA0 | 0xA1))
        || (i.mnemonic() == M::Int && !matches!(i.immediate8(), 0x08..=0x1C | 0x20 | 0x21 | 0x2F | 0x33 | 0x67))
        || bytes.starts_with(&[0, 0]) || i.cpuid_features().iter().any(|f| !matches!(f, iced_x86::CpuidFeature::INTEL8086 | iced_x86::CpuidFeature::INTEL8086_ONLY | iced_x86::CpuidFeature::INTEL186 | iced_x86::CpuidFeature::INTEL286 | iced_x86::CpuidFeature::INTEL386))
}

/// The interrupt handlers the program gives DOS: `mov dx,offset` a few instructions before int 21h with AH=25h, and DS
/// from CS or from a relocated segment
fn vectors(all: &[((u32, u32), Instruction)], relocs: &BTreeSet<u32>, u: &Unit) -> Vec<(u32, u32)> {
    use Mnemonic as M;
    let mut out = Vec::new();
    for (n, ((cs, _), i)) in all.iter().enumerate() {
        if i.mnemonic() != M::Int || i.immediate8() != 0x21 { continue; }
        let before = &all[n.saturating_sub(8)..n];
        let set = |r: Register| before.iter().rev().find(|(at, j)| at.0 == *cs && j.mnemonic() == M::Mov && j.op0_kind() == OpKind::Register && j.op0_register() == r && is_imm(j.op1_kind()));
        if !(set(Register::AX).is_some_and(|(_, j)| j.immediate(1) >> 8 & 0xFF == 0x25) || set(Register::AH).is_some_and(|(_, j)| j.immediate(1) == 0x25)) { continue; }
        let Some((_, dx)) = set(Register::DX) else { continue };
        let relocated = before.iter().find(|((s, ip), j)| j.mnemonic() == M::Mov && j.op1_kind() == OpKind::Immediate16 && u.at(*s, *ip).is_some_and(|a| relocs.range(a as u32..(a + j.len()) as u32).next().is_some()));
        let at = (relocated.map_or(*cs, |(_, j)| u32::from(j.immediate16())), dx.immediate(1) as u32);
        if u.at(at.0, at.1).is_some() { out.push(at); }
    }
    out
}
fn all_code(k: &Known) -> Vec<((u32, u32), Instruction)> { k.code.iter().map(|(a, i)| (*a, *i)).collect() }

/// What discovery knows of a unit
#[derive(Default)]
struct Known { code: BTreeMap<(u32, u32), Instruction>, entries: BTreeSet<(u32, u32)>, cover: Vec<u8> /* 1: an instruction starts, 2: goes on */, cases: BTreeSet<(u32, u32)> /* where a table of a jump's goes, inside a function */, invalid: BTreeSet<(u32, u32)> }

impl Known {
    fn flood(&mut self, u: &Unit, start: (u32, u32)) {
        let mut todo = vec![start];
        while let Some((cs, mut ip)) = todo.pop() {
            let mut before: Option<Instruction> = None;
            while !self.code.contains_key(&(cs, ip)) {
                let Some((i, _)) = u.insn(cs, ip) else { self.invalid.insert((cs, ip)); break };
                self.code.insert((cs, ip), i);
                let a = u.at(cs, ip).unwrap();
                for k in 0..i.len() { self.cover[a + k] |= if k == 0 { 1 } else { 2 }; }
                // (a call to zeros is one to a buffer the program writes code into, Arena's image scaler: rt/dos/real.c made)
                if let Some(t) = target(&i, cs).filter(|t| u.at(t.0, t.1).is_some_and(|a| !u.bytes[a..].starts_with(&[0, 0, 0, 0]))) {
                    if matches!(i.flow_control(), FlowControl::Call) || t.0 != cs { self.entries.insert(t); }
                    todo.push(t);
                }
                if !goes_on(&i) || ends(&i, before.as_ref()) { break; }
                before = Some(i);
                ip = i.next_ip() as u32;
            }
        }
    }
    /// Whether what starts at (cs, ip), not known yet, reads as code: every path of it stays outside what is known but
    /// at instructions' starts, meets nothing unlikely, and one of them returns or jumps to known code
    fn plausible(&self, u: &Unit, cs: u32, ip: u32) -> bool {
        let (mut seen, mut todo, mut done): (BTreeSet<u32>, _, _) = (BTreeSet::new(), vec![ip], false);
        while let Some(mut ip) = todo.pop() {
            let mut before: Option<Instruction> = None;
            loop {
                if !seen.insert(ip) { break; }
                if seen.len() > 6000 { return false; }
                let Some((i, _)) = u.insn(cs, ip) else { return false };
                let a = u.at(cs, ip).unwrap();
                if self.cover[a] & 1 != 0 { done = true; break; }
                if self.cover[a] != 0 || unlikely(&i, &u.bytes[a..]) { return false; }
                if let Some(t) = target(&i, cs) {
                    let Some(at) = u.at(t.0, t.1) else { return false };
                    if self.cover[at] == 2 { return false; }
                    if t.0 == cs && i.flow_control() != FlowControl::Call { todo.push(t.1); }
                }
                // (an interrupt handler may end in the one before it: jmp far [cs:old])
                if matches!(i.flow_control(), FlowControl::Return) || (i.mnemonic() == Mnemonic::Jmp && i.is_jmp_far_indirect()) { done = true; }
                if !goes_on(&i) || ends(&i, before.as_ref()) { break; }
                before = Some(i);
                ip = i.next_ip() as u32;
            }
        }
        done && seen.len() >= 2
    }
    /// A few instructions from (cs, ip) on, none of them unlikely: enough for what a pointer already says is code
    fn reads_as_code(&self, u: &Unit, cs: u32, mut ip: u32) -> bool {
        for _ in 0..6 {
            let Some((i, _)) = u.insn(cs, ip) else { return false };
            if unlikely(&i, &u.bytes[u.at(cs, ip).unwrap()..]) { return false; }
            if !goes_on(&i) { return true; }
            ip = i.next_ip() as u32;
        }
        true
    }
    fn try_entry(&mut self, u: &Unit, cs: u32, ip: u32) -> bool {
        let Some(a) = u.at(cs, ip) else { return false };
        if self.entries.contains(&(cs, ip)) { return false; }
        if !self.code.contains_key(&(cs, ip)) && (self.cover[a] != 0 || !self.plausible(u, cs, ip)) { return false; }
        self.entries.insert((cs, ip));
        self.flood(u, (cs, ip));
        true
    }
    /// The tables of `jmp cs:[table+bx]`: offsets, up to the first code after them or a word that is none. One whose code
    /// is known already (the case before it falls into it) is a place to enter its function at
    fn tables(&mut self, u: &Unit) -> bool {
        let found: Vec<(u32, u32)> = self.code.iter().filter(|(_, i)| i.flow_control() == FlowControl::IndirectBranch && i.op0_kind() == OpKind::Memory && i.memory_size().size() == 2
            && i.memory_segment() == Register::CS && (i.memory_base() != Register::None || i.memory_index() != Register::None)).map(|((cs, _), i)| (*cs, i.memory_displacement32() & 0xFFFF)).collect();
        let mut any = false;
        for (cs, table) in found {
            let mut end = 0x1_0000;
            for p in (table..table + 1024).step_by(2) {
                let (Some(a), Some(_)) = (u.at(cs, p), u.at(cs, p + 1)) else { break };
                if p >= end || self.cover[a] != 0 || self.cover[a + 1] != 0 { break; }
                let t = (cs, u32::from(u16::from_le_bytes([u.bytes[a], u.bytes[a + 1]])));
                if self.code.contains_key(&t) { if !self.entries.contains(&t) { any |= self.cases.insert(t); } }
                else if u.at(cs, t.1).is_some_and(|a| self.cover[a] == 0) && u.insn(cs, t.1).is_some() && self.reads_as_code(u, cs, t.1) { self.entries.insert(t); self.flood(u, t); any = true; } else { break; }
                if t.1 > table { end = end.min(t.1); }
            }
        }
        any
    }
}

fn discover(u: &Unit, relocs: &BTreeSet<u32>, hints: &[(u32, u32)]) -> Known {
    let mut k = Known { cover: vec![0; u.bytes.len()], ..Default::default() };
    for &s in &u.seeds {
        let at = if u.base.is_some() { (s >> 16, s & 0xFFFF) } else { (0, s) };
        k.entries.insert(at); k.flood(u, at);
    }
    let word = |a: usize| u32::from(u16::from_le_bytes([u.bytes[a], u.bytes[a + 1]]));
    if u.base.is_none() {
        // a driver installs its interrupt handler: an offset of its code as an immediate, after a routine's end
        loop {
            let ends_code = |v: u32| v > 0x40 && (v as usize) < u.bytes.len() && matches!(u.bytes[v as usize - 1], 0xC3 | 0xCB | 0xCF);
            let found: Vec<u32> = k.code.values().filter(|i| i.mnemonic() == Mnemonic::Mov && i.op1_kind() == OpKind::Immediate16).map(|i| u32::from(i.immediate16())).filter(|v| ends_code(*v)).collect();
            let more = k.tables(u);
            if !found.into_iter().fold(false, |any, v| k.try_entry(u, 0, v) || any) && !more { return k; }
        }
    }
    let segments: BTreeSet<u32> = relocs.iter().map(|&r| word(r as usize)).filter(|s| s << 4 >= u.base.unwrap()).collect();
    for &(cs, ip) in hints { k.entries.insert((cs, ip)); k.flood(u, (cs, ip)); }
    loop {
        let mut any = k.tables(u);
        let code_segments: BTreeSet<u32> = k.code.keys().map(|c| c.0).collect();
        // far pointers in data (an offset, then a relocated segment), and in code: an offset among the immediates near
        // the relocated one (`push seg; push off`, `mov [p+2],seg; mov [p],off`)
        for &r in relocs {
            let (r, s) = (r as usize, word(r as usize));
            if r >= 2 && k.cover[r] == 0 && code_segments.contains(&s) { any |= k.try_entry(u, s, word(r - 2)); }
        }
        let (mut near, mut stored): (Vec<(u32, u32)>, Vec<(u32, u32)>) = Default::default();
        let all: Vec<(&(u32, u32), &Instruction)> = k.code.iter().collect();
        for (n, ((cs, ip), i)) in all.iter().enumerate() {
            if i.op_count() == 0 || i.op_kind(i.op_count() - 1) != OpKind::Immediate16 || target(i, *cs).is_some() { continue; }
            let seg = u32::from(i.immediate16());
            let at = u.at(*cs, *ip).unwrap() as u32;
            if !code_segments.contains(&seg) || relocs.range(at..at + i.len() as u32).next().is_none() { continue; }
            for (_, j) in &all[n.saturating_sub(3)..(n + 4).min(all.len())] {
                if j.op_count() == 0 || !matches!(j.mnemonic(), Mnemonic::Mov | Mnemonic::Push) { continue; }
                if matches!(j.op_kind(j.op_count() - 1), OpKind::Immediate16) && j.ip() != i.ip() {
                    near.push((seg, u32::from(j.immediate16())));
                    // a far pointer stored whole: `mov word [p],off` and `mov word [p+2],seg`
                    let store = |k: &Instruction| (k.mnemonic() == Mnemonic::Mov && k.op0_kind() == OpKind::Memory && k.memory_size().size() == 2).then(|| (k.memory_segment(), k.memory_base(), k.memory_index(), k.memory_displacement32()));
                    if let (Some(hi), Some(lo)) = (store(i), store(j)) {
                        if hi.0 == lo.0 && hi.1 == lo.1 && hi.2 == lo.2 && lo.3.wrapping_add(2) & 0xFFFF == hi.3 & 0xFFFF { stored.push((seg, u32::from(j.immediate16()))); }
                    }
                }
            }
        }
        // (one of a segment that has code; its first instruction decodes, and is none's middle: else it points at data)
        for (s, o) in stored { if u.at(s, o).is_some_and(|a| k.cover[a] != 2) && u.insn(s, o).is_some() && !k.entries.contains(&(s, o)) && k.reads_as_code(u, s, o) { k.entries.insert((s, o)); k.flood(u, (s, o)); any = true; } }
        for (s, o) in vectors(&all_code(&k), relocs, u) { if k.entries.insert((s, o)) { k.flood(u, (s, o)); any = true; } }
        // the gaps: what follows a routine's end is the next routine, whether or not anything shown calls it (Arena's
        // tables of near functions)
        let last = k.code.keys().map(|c| (c.0 << 4) + c.1 - u.base.unwrap()).max().unwrap_or(0) as usize;
        let starts: Vec<(usize, u32)> = k.code.iter().filter(|(_, i)| !goes_on(i)).map(|((cs, ip), i)| (u.at(*cs, *ip).unwrap() + i.len(), *cs)).collect();
        for (mut a, cs) in starts {
            let mut skipped = 0;
            while a < last && k.cover[a] == 0 && matches!(u.bytes[a], 0 | 0x90) && skipped < 16 { a += 1; skipped += 1; }
            if a >= last || k.cover[a] != 0 { continue; }
            let linear = a as u32 + u.base.unwrap();
            let seg = if linear >> 4 > cs { segments.range(cs + 1..=linear >> 4).next_back().copied().unwrap_or(cs) } else { cs };
            if linear - (seg << 4) >= 0x1_0000 { continue; }
            let ip = linear - (seg << 4);
            // (a routine that is only a return, which is too little for plausible(): what follows it is next)
            if matches!(u.bytes[a], 0xC3 | 0xCB) && !k.entries.contains(&(seg, ip)) { k.entries.insert((seg, ip)); k.flood(u, (seg, ip)); any = true; } else { any |= k.try_entry(u, seg, ip); }
        }
        if any { continue; }
        // what may be a pointer and may not, when the rest has found all it can (what is known by then rules most of
        // the wrong ones out)
        for (s, o) in near { any |= k.try_entry(u, s, o); }
        // near routines given as an offset (`mov di,1644h; call di`): one that starts where another ended
        let offsets: BTreeSet<(u32, u32)> = k.code.iter().filter(|(_, i)| matches!(i.mnemonic(), Mnemonic::Mov | Mnemonic::Push) && i.op_kind(i.op_count() - 1) == OpKind::Immediate16).map(|((cs, _), i)| (*cs, u32::from(i.immediate16()))).collect();
        for (cs, v) in offsets { if u.at(cs, v).is_some_and(|a| a > 0 && k.cover[a] == 0 && matches!(u.bytes[a - 1], 0xC3 | 0xCB | 0xCF)) { any |= k.try_entry(u, cs, v); } }
        // a table of (number, offset) pairs up to 0FFFFh, as Miles' library has one of its own functions: each follows
        // a routine's end
        for a in 0..last {
            if k.cover[a] != 0 || k.cover[a - usize::from(a > 0)] == 0 { continue; }   // (the first byte after some code)
            let linear = a as u32 + u.base.unwrap();
            let Some(&seg) = code_segments.range(..=linear >> 4).next_back() else { continue };
            let pairs: Vec<(u32, u32)> = (a..u.bytes.len() - 4).step_by(4).map(|p| (word(p), word(p + 2))).take_while(|p| p.0 != 0xFFFF).take(256).collect();
            if pairs.len() < 4 || pairs.len() == 256 || !pairs.iter().all(|&(_, o)| u.at(seg, o).is_some_and(|a| a > 0 && matches!(u.bytes[a - 1], 0xC3 | 0xCB | 0xCF)) && k.reads_as_code(u, seg, o)) { continue; }
            for (_, o) in pairs { if k.entries.insert((seg, o)) { k.flood(u, (seg, o)); any = true; } }
        }
        if !any { return k; }
    }
}

// ---- the C of an instruction ----
fn seg_index(r: Register) -> usize { match r { Register::ES => 0, Register::CS => 1, Register::SS => 2, Register::DS => 3, Register::FS => 4, _ => 5 } }
fn seg_base(r: Register) -> String {
    match (r, CODE.with(|c| c.get())) { (Register::CS, Some(b)) => format!("0x{b:x}u"), _ => format!("c->sb[{}]", seg_index(r)) }
}
/// The base a 16-bit instruction's memory operand adds (main.rs ea32)
pub fn segment(i: &Instruction) -> String { if i.mnemonic() == Mnemonic::Lea { String::new() } else { seg_base(i.memory_segment()) } }
/// The address of a byte of the code, at offset `a` of its segment
fn code_at(a: u64) -> String { format!("({}+0x{a:x}u)", seg_base(Register::CS)) }
/// An immediate or a displacement the program writes over (main.rs patched_field), `a` its offset in the code segment
pub fn patched(a: u64, size: u64, bits: usize) -> String {
    let at = code_at(a);
    let n = 8 * size as usize;
    format!("(u{bits})(s{})((s{n})M{n}({at}))", bits.max(n))
}

/// An instruction that is not a jump, where 16-bit code differs. None: the 32-bit emitter has it
pub fn insn(i: &Instruction) -> Option<String> {
    use Mnemonic as M;
    let m = i.mnemonic();
    let sreg = |n: u32| n < i.op_count() && i.op_kind(n) == OpKind::Register && i.op_register(n).is_segment_register();
    let slot = i.stack_pointer_increment().unsigned_abs() * 8;
    let set = |s: usize, v: &str| format!("D16_SEG(c,{s},{v});");
    Some(match m {
        M::In => {
            let port = if is_imm(i.op_kind(1)) { format!("0x{:x}", i.immediate(1)) } else { "(u16)R[RDX]".into() };
            wr(i, 0, &format!("rt_in(c,{port},{})", i.op_register(0).size()))
        }
        M::Out => {
            let port = if is_imm(i.op_kind(0)) { format!("0x{:x}", i.immediate(0)) } else { "(u16)R[RDX]".into() };
            format!("rt_out(c,{port},{},{});", i.op_register(1).size(), rreg(i.op_register(1)))
        }
        M::Cli => "dos_if=0;".into(),
        M::Sti => "dos_if=1;".into(),
        M::Hlt => "c->jf=f;rt_hlt(c);f=c->jf;".into(),
        M::Mov if sreg(0) => set(seg_index(i.op0_register()), &rd(i, 1)),
        M::Mov if sreg(1) => wr(i, 0, &format!("c->sel[{}]", seg_index(i.op_register(1)))),
        M::Push if sreg(0) => format!("PUSH{slot}S(c->sel[{}]);", seg_index(i.op_register(0))),
        M::Pop if sreg(0) => format!("{{u16 s_=(u16)POP{slot}S();{}}}", set(seg_index(i.op_register(0)), "s_")),
        M::Push => {
            let v = if is_imm(i.op_kind(0)) && PATCH.with(|p| p.get())[2] == 0 { format!("(u{slot})0x{:x}ull", i.immediate(0)) }
                else if is_imm(i.op_kind(0)) { let [_, _, a, n] = PATCH.with(|p| p.get()); patched(a, n, slot as usize) } else { rd(i, 0) };
            format!("{{u{slot} t={v};PUSH{slot}S(t);}}")
        }
        M::Pop => format!("{{u{slot} t=POP{slot}S();{}}}", wr(i, 0, "t")),
        M::Les | M::Lds | M::Lfs | M::Lgs | M::Lss => {
            let s = match m { M::Les => 0, M::Lss => 2, M::Lds => 3, M::Lfs => 4, _ => 5 };
            let n = i.op0_register().size();
            format!("{{u32 a_={};u16 s_=M16(a_+{n});{}{}}}", ea(i), wr(i, 0, &format!("M{}(a_)", n * 8)), set(s, "s_"))
        }
        M::Pushf | M::Pushfd => format!("{{u32 t=D16_FLAGS(c,&f);PUSH{slot}S(t);}}"),
        M::Popf | M::Popfd => format!("{{u32 t=POP{slot}S();d16_set_flags(c,&f,t);}}"),
        M::Pusha => "{u16 sp=(u16)R[RSP];PUSH16S(R[0]);PUSH16S(R[1]);PUSH16S(R[2]);PUSH16S(R[3]);PUSH16S(sp);PUSH16S(R[5]);PUSH16S(R[6]);PUSH16S(R[7]);}".into(),
        M::Popa => "R16_SET(7,POP16S());R16_SET(6,POP16S());R16_SET(5,POP16S());(void)POP16S();R16_SET(3,POP16S());R16_SET(2,POP16S());R16_SET(1,POP16S());R16_SET(0,POP16S());".into(),
        M::Pushad => "{u32 sp=(u32)R[RSP];PUSH32S(R[0]);PUSH32S(R[1]);PUSH32S(R[2]);PUSH32S(R[3]);PUSH32S(sp);PUSH32S(R[5]);PUSH32S(R[6]);PUSH32S(R[7]);}".into(),
        M::Popad => "R[7]=POP32S();R[6]=POP32S();R[5]=POP32S();(void)POP32S();R[3]=POP32S();R[2]=POP32S();R[1]=POP32S();R[0]=POP32S();".into(),
        M::Leave if i.code() == iced_x86::Code::Leaved => "R16_SET(4,R[RBP]);R[5]=POP32S();".into(),
        M::Leave => "R16_SET(4,R[RBP]);R16_SET(5,POP16S());".into(),
        // (with an operand-size prefix the frame's links are 4 bytes each, as `leave` pops them)
        M::Enter if i.code() == iced_x86::Code::Enterd_imm16_imm8 => {
            let (size, level) = (i.immediate(0) & 0xFFFF, i.immediate(1) & 31);
            let mut s = String::from("{PUSH32S(R[RBP]);u32 fp=(u32)R[RSP];");
            for _ in 1..level { s.push_str("R16_SET(5,R[RBP]-4);PUSH32S(M32(c->sb[2]+(u16)R[RBP]));"); }
            if level > 0 { s.push_str("PUSH32S(fp);"); }
            write!(s, "R[5]=fp;R16_SET(4,R[RSP]-0x{size:x});}}").unwrap();   // (the whole of EBP, with a 16-bit stack too)
            s
        }
        M::Enter if i.immediate(1) & 31 == 0 => format!("PUSH16S(R[RBP]);R16_SET(5,R[RSP]);R16_SET(4,R[RSP]-0x{:x});", i.immediate(0) & 0xFFFF),
        M::Enter => {
            let (size, level) = (i.immediate(0) & 0xFFFF, i.immediate(1) & 31);
            let mut s = String::from("{PUSH16S(R[RBP]);u16 fp=(u16)R[RSP];");
            for _ in 1..level { s.push_str("R16_SET(5,R[RBP]-2);PUSH16S(M16(c->sb[2]+(u16)R[RBP]));"); }
            write!(s, "PUSH16S(fp);R16_SET(5,fp);R16_SET(4,R[RSP]-0x{size:x});}}").unwrap();
            s
        }
        M::Xlatb => format!("R[0]=(R[0]&~0xFFull)|M8({}+(u16)(R[RBX]+(u8)R[0]));", segment(i)),
        M::Cld => "f.df=0;".into(),
        M::Std => "f.df=1;".into(),
        M::Aam => format!("{{u8 a_=(u8)R[0];R16_SET(0,(a_/{n})<<8|a_%{n});logic8(&f,(u8)R[0]);}}", n = i.immediate(0).max(1)),
        M::Aad => format!("R16_SET(0,(u8)((u8)R[0]+(u8)(R[0]>>8)*{}));logic8(&f,(u8)R[0]);", i.immediate(0)),
        _ if i.is_string_instruction() => {
            let n = match m {
                M::Movsb | M::Stosb | M::Lodsb | M::Cmpsb | M::Scasb | M::Insb | M::Outsb => 1,
                M::Movsw | M::Stosw | M::Lodsw | M::Cmpsw | M::Scasw | M::Insw | M::Outsw => 2,
                M::Movsd | M::Stosd | M::Lodsd | M::Cmpsd | M::Scasd | M::Insd | M::Outsd => 4,
                _ => return None,
            };
            let b = n * 8;
            // the registers' width: SI, DI and CX, or with an address-size prefix ESI, EDI and ECX
            let wide = (0..i.op_count()).any(|k| matches!(i.op_kind(k), OpKind::MemorySegESI | OpKind::MemoryESEDI));
            let a = if wide { "u32" } else { "u16" };
            let step = |r: usize| if wide { format!("R[{r}]=(u32)(R[{r}]+d);") } else { format!("R16_SET({r},R[{r}]+d);") };
            let src = format!("M{b}({}+({a})R[6])", if m == M::Stosb || m == M::Stosw || m == M::Stosd { String::new() } else { seg_base(if i.segment_prefix() == Register::None { Register::DS } else { i.segment_prefix() }) });
            let dst = format!("M{b}(c->sb[0]+({a})R[7])");
            let (si, di) = (step(6), step(7));
            let rep = i.has_rep_prefix() || i.has_repne_prefix();
            let one = match m {
                M::Movsb | M::Movsw | M::Movsd if rep && !wide => return Some(format!("d16_rep_movs(c,f.df,{n},{});", seg_base(if i.segment_prefix() == Register::None { Register::DS } else { i.segment_prefix() }))),
                M::Stosb | M::Stosw | M::Stosd if rep && !wide => return Some(format!("d16_rep_stos(c,f.df,{n});")),
                M::Movsb | M::Movsw | M::Movsd => format!("{dst}={src};{si}{di}"),
                M::Stosb | M::Stosw | M::Stosd => format!("{dst}=(u{b})R[0];{di}"),
                M::Lodsb | M::Lodsw | M::Lodsd => format!("{}{si}", wreg(reg_of(n), &src)),
                M::Cmpsb | M::Cmpsw | M::Cmpsd => format!("(void)sub{b}(&f,{src},{dst},0);{si}{di}"),
                M::Scasb | M::Scasw | M::Scasd => format!("(void)sub{b}(&f,(u{b})R[0],{dst},0);{di}"),
                M::Insb | M::Insw | M::Insd => format!("{dst}=(u{b})rt_in(c,(u16)R[RDX],{n});{di}"),
                _ => format!("rt_out(c,(u16)R[RDX],{n},{src});{si}"),
            };
            let dir = format!("s32 d=f.df?-{n}:{n};");
            if !rep { return Some(format!("{{{dir}{one}}}")); }
            let dec = if wide { "R[1]=(u32)(R[1]-1);" } else { "R16_SET(1,R[1]-1);" };
            let stop = if !matches!(m, M::Cmpsb | M::Cmpsw | M::Cmpsd | M::Scasb | M::Scasw | M::Scasd) { "" } else if i.has_repne_prefix() { "if(f.zf)break;" } else { "if(!f.zf)break;" };
            format!("{{{dir}while(({a})R[1]){{{one}{dec}{stop}}}}}")
        }
        _ => return None,
    })
}

struct Unit16<'a> { n: usize, u: &'a Unit, k: &'a Known, patched: BTreeSet<u32> }

/// The offsets of a unit's immediates and displacements its code writes over: a store to CS:[a constant] inside an
/// instruction. Linear addresses in the program, offsets in a driver
fn patches(u: &Unit, k: &Known) -> BTreeSet<u32> {
    let mut info = InstructionInfoFactory::new();
    let mut p = BTreeSet::new();
    for ((cs, _), i) in &k.code {
        if i.op_count() == 0 || i.op0_kind() != OpKind::Memory || i.memory_base() != Register::None || i.memory_index() != Register::None || i.memory_segment() != Register::CS { continue; }
        if !matches!(info.info(i).op0_access(), OpAccess::Write | OpAccess::ReadWrite | OpAccess::CondWrite) { continue; }
        let Some(a) = u.at(*cs, i.memory_displacement32()) else { continue };
        for b in a..a + i.memory_size().size().max(1) { if k.cover.get(b).is_some_and(|c| *c != 0) { p.insert(b as u32); } }
    }
    p
}

impl Unit16<'_> {
    fn csb(&self, cs: u32) -> String { if self.u.base.is_some() { format!("0x{cs:x}u") } else { "c->sel[1]".into() } }
    /// The C of a function, and the addresses after its calls: where it can be entered again
    fn func(&self, em: &mut Emit, cs: u32, entry: u32) -> (String, BTreeSet<u32>) {
        // its code: what the entry reaches without going through another entry
        let mut code: BTreeMap<u32, Instruction> = BTreeMap::new();
        let (mut leaders, mut resumes) = (BTreeSet::from([entry]), BTreeSet::new());
        let mut todo = vec![entry];
        // int 0 may come of it: its handler returns to the instruction, or past it
        let divides = |i: &Instruction| matches!(i.mnemonic(), Mnemonic::Div | Mnemonic::Idiv) || i.mnemonic() == Mnemonic::Aam && i.immediate(0) == 0;
        let inside = |ip: u32| ip == entry || !self.k.entries.contains(&(cs, ip));
        while let Some(mut ip) = todo.pop() {
            let mut before: Option<Instruction> = None;
            while inside(ip) && !code.contains_key(&ip) {
                let Some(&i) = self.k.code.get(&(cs, ip)) else { break };
                code.insert(ip, i);
                let next = i.next_ip() as u32;
                let far = i.op0_kind() == OpKind::FarBranch16;
                if let Some((_, t)) = target(&i, cs).filter(|_| i.op_count() > 0 && !far && i.flow_control() != FlowControl::Call) { leaders.insert(t); todo.push(t); }
                if matches!(i.flow_control(), FlowControl::Call | FlowControl::IndirectCall | FlowControl::Interrupt) || divides(&i) { resumes.insert(next); leaders.insert(next); }
                if divides(&i) { resumes.insert(ip); leaders.insert(ip); }
                if !goes_on(&i) || ends(&i, before.as_ref()) { break; }
                before = Some(i);
                ip = next;
            }
        }
        resumes.retain(|r| code.contains_key(r));
        for ip in code.keys().filter(|ip| self.k.cases.contains(&(cs, **ip))) { resumes.insert(*ip); leaders.insert(*ip); }
        let me = key(self.n, cs, entry);
        let csb = self.csb(cs);
        CODE.with(|c| c.set(self.u.base.map(|_| cs << 4)));
        let mut s = format!("void f_{me:x}(Cpu*__restrict c){{Flags f=c->jf;(void)f;\n");
        s.push_str("if(__builtin_expect(c->resume!=0,0)){u32 r_=(u32)c->resume;c->resume=0;switch(r_){");
        for r in &resumes { write!(s, "case 0x{r:x}:goto L_{r:x};").unwrap(); }
        writeln!(s, "}}}}\ngoto L_{entry:x};").unwrap();
        // a jump: inside this function, into another one, or to where nothing is known (the runtime says so)
        let go = |t: u32| -> String {
            if code.contains_key(&t) { return format!("goto L_{t:x};"); }
            let (k, known) = (key(self.n, cs, t), self.k.entries.contains(&(cs, t)));
            format!("c->jf=f;d16_ip=0x{t:x};{}return;", if known { format!("D16_TAIL(f_{k:x});") } else { String::new() })
        };
        let back = |next: u32| format!("if(__builtin_expect(d16_ip!=0x{next:x}||c->sel[1]!={csb},0))return;f=c->jf;");
        let empty = Func { insns: BTreeMap::new(), leaders: BTreeSet::new(), tables: BTreeMap::new(), opened: BTreeSet::new(), pads: BTreeSet::new(), data: Vec::new(), bad: false, alts: BTreeSet::new(), rets: BTreeSet::new() };
        let none = BTreeSet::new();
        em.lazy = None;
        let mut prev: Option<u32> = None;   // where the instruction before goes on
        let mut before: Option<Instruction> = None;
        for (&ip, i) in &code {
            if let Some(p) = prev.filter(|p| *p != ip) { writeln!(s, "{}", go(p)).unwrap(); leaders.insert(p); }
            // (every instruction something jumps over to: overlapping code has its label too)
            if leaders.contains(&ip) || prev != Some(ip) { em.lazy = None; writeln!(s, "L_{ip:x}:;").unwrap(); if em.trace_pc { writeln!(s, "rt_pc(c,({}<<4)+0x{ip:x}u);", csb).unwrap(); } }
            let next = i.next_ip() as u32;
            use Mnemonic as M;
            let m = i.mnemonic();
            // what the program writes over of this instruction: its displacement and its immediate (or where it goes) are
            // read from memory, and any other byte must be what it was
            let a = self.u.at(cs, ip).unwrap() as u32;
            let written: Vec<u32> = self.patched.range(a..a + i.len() as u32).map(|b| b - a).collect();
            let (mut patch, mut selector) = ([0u64; 4], 0u64);
            if !written.is_empty() {
                let (_, co) = self.u.insn(cs, ip).unwrap();
                let hit = |o: usize, n: usize| written.iter().any(|b| (o..o + n).contains(&(*b as usize)));
                if co.has_displacement() && hit(co.displacement_offset(), co.displacement_size()) { patch[0] = u64::from(ip) + co.displacement_offset() as u64; patch[1] = co.displacement_size() as u64; }
                if co.has_immediate() && hit(co.immediate_offset(), co.immediate_size()) { patch[2] = u64::from(ip) + co.immediate_offset() as u64; patch[3] = co.immediate_size() as u64; }
                if i.op_count() > 0 && i.op0_kind() == OpKind::FarBranch16 { selector = u64::from(ip) + co.immediate_offset2() as u64; }
            }
            let t = target(i, cs);
            // (a direct jump's distance, written over: where it goes now)
            let moved = (patch[2] != 0 && t.is_some() && selector == 0).then(|| format!("(u16)(0x{next:x}u+{})", patched(patch[2], patch[3], 32)));
            let near = |t: u32| {
                let g = go(t);
                let g = if t <= ip { format!("{{D16_POLL(0x{t:x});{g}}}") } else { g };
                match &moved { Some(m) => format!("{{u16 t_={m};if(t_!=0x{t:x}){{D16_POLL(0x{ip:x});c->jf=f;d16_ip=t_;D16_ENTER(c);return;}}}}{g}"), None => g }
            };
            PATCH.with(|p| p.set(patch));
            let pop = |n: u64| format!("R16_SET(4,R[RSP]+{n});");
            let extra = if i.op_count() == 1 { i.immediate(0) } else { 0 };
            let wide = i.op_count() > 0 && i.op0_kind() == OpKind::Memory && i.memory_size().size() > 4;
            // (with an operand-size prefix a call pushes 4 bytes for each part of its return address, and a return pops them)
            use iced_x86::Code as C;
            let big = matches!(i.code(), C::Call_rel32_32 | C::Call_rm32 | C::Call_ptr1632 | C::Call_m1632 | C::Retnd | C::Retnd_imm16 | C::Retfd | C::Retfd_imm16);
            let pushed = |far: bool| if big { format!("{}PUSH32S(0x{next:x});", if far { format!("PUSH32S({csb});") } else { String::new() }) } else { format!("{}PUSH16S(0x{next:x});", if far { format!("PUSH16S({csb});") } else { String::new() }) };
            let popped = if big { "POP32S()" } else { "POP16S()" };
            let body = match m {
                // (`call far` and `jmp far` to an address of 48 bits in the code: none met)
                _ if i.op_count() > 0 && i.op0_kind() == OpKind::FarBranch32 => { *em.unimpl.entry(format!("{m:?}")).or_insert(0) += 1; format!("c->jf=f;rt_unimpl(0x{ip:x});") }
                M::Aam if i.immediate(0) == 0 => format!("{{c->jf=f;d16_int(c,0,0x{ip:x});return;}}"),
                M::Int if patch[2] != 0 => format!("{{c->jf=f;d16_int(c,M8({}),0x{next:x});{}}}", code_at(patch[2]), back(next)),
                _ if ends(i, before.as_ref()) => format!("c->jf=f;d16_int(c,0x{:x},0x{next:x});return;", i.immediate8()),
                M::Int | M::Int3 | M::Into => {
                    let n = match m { M::Int => i.immediate8(), M::Int3 => 3, _ => 4 };
                    format!("{}{{c->jf=f;d16_int(c,0x{n:x},0x{next:x});{}}}", if m == M::Into { "if(f.of)" } else { "" }, back(next))
                }
                M::Call | M::Jmp if selector != 0 && (patch[2] != 0 || written.iter().any(|b| u64::from(ip + b) >= selector)) => {
                    let push = if m == M::Call { pushed(true) } else { format!("D16_POLL(0x{ip:x});") };
                    format!("{{{push}u16 o_=M16({}),s_=M16({});c->jf=f;D16_SEG(c,1,s_);d16_ip=o_;D16_ENTER(c);{}}}", code_at(selector - 2), code_at(selector), if m == M::Call { back(next) } else { "return;".into() })
                }
                M::Call if i.op0_kind() == OpKind::FarBranch16 => {
                    let (s1, o) = t.unwrap();
                    let call = if self.k.entries.contains(&(s1, o)) { format!("D16_TAIL(f_{:x});", key(self.n, s1, o)) } else { "D16_ENTER(c);".into() };
                    format!("{}c->jf=f;D16_SEG(c,1,0x{s1:x});d16_ip=0x{o:x};{call}{}", pushed(true), back(next))
                }
                M::Call if moved.is_some() => format!("{{u16 t_={};{}c->jf=f;d16_ip=t_;D16_ENTER(c);{}}}", moved.as_ref().unwrap(), pushed(false), back(next)),
                M::Call if t.is_some() => {
                    let o = t.unwrap().1;
                    let call = if self.k.entries.contains(&(cs, o)) { format!("D16_TAIL(f_{:x});", key(self.n, cs, o)) } else { "D16_ENTER(c);".into() };
                    format!("{}c->jf=f;d16_ip=0x{o:x};{call}{}", pushed(false), back(next))
                }
                M::Call | M::Jmp if i.is_call_far_indirect() || i.is_jmp_far_indirect() => {
                    let ptr = if wide { "u32 o_=M32(a_);u16 s_=M16(a_+4);" } else { "u32 o_=M16(a_);u16 s_=M16(a_+2);" };
                    let push = if m == M::Call { pushed(true) } else { format!("D16_POLL(0x{ip:x});") };
                    format!("{{u32 a_={};{ptr}{push}c->jf=f;D16_SEG(c,1,s_);d16_ip=(u16)o_;D16_ENTER(c);{}}}", ea(i), if m == M::Call { back(next) } else { "return;".into() })
                }
                M::Call => format!("{{u16 t_=(u16){};{}c->jf=f;d16_ip=t_;D16_ENTER(c);{}}}", rd(i, 0), pushed(false), back(next)),
                M::Jmp if i.op0_kind() == OpKind::FarBranch16 => {
                    let (s1, o) = t.unwrap();
                    let call = if self.k.entries.contains(&(s1, o)) { format!("D16_TAIL(f_{:x});", key(self.n, s1, o)) } else { "D16_ENTER(c);".into() };
                    format!("D16_POLL(0x{ip:x});c->jf=f;D16_SEG(c,1,0x{s1:x});d16_ip=0x{o:x};{call}return;")
                }
                M::Jmp if t.is_some() => near(t.unwrap().1),
                M::Jmp => format!("{{D16_POLL(0x{ip:x});u16 t_=(u16){};c->jf=f;d16_ip=t_;D16_ENTER(c);return;}}", rd(i, 0)),
                M::Ret => format!("d16_ip=(u16){popped};{}c->jf=f;return;", if extra != 0 { pop(extra) } else { String::new() }),
                M::Retf => format!("d16_ip=(u16){popped};{{u16 s_=(u16){popped};D16_SEG(c,1,s_);}}{}c->jf=f;return;", if extra != 0 { pop(extra) } else { String::new() }),
                M::Iret => "d16_ip=POP16S();{u16 s_=POP16S();D16_SEG(c,1,s_);u32 t=POP16S();d16_set_flags(c,&f,t);}c->jf=f;return;".into(),
                M::Loop | M::Loope | M::Loopne | M::Jcxz | M::Jecxz => {
                    let e = m == M::Jecxz || (m != M::Jcxz && format!("{:?}", i.code()).ends_with("_ECX"));
                    let (dec, v) = if e { ("R[1]=(u32)(R[1]-1);", "(u32)R[1]") } else { ("R16_SET(1,R[1]-1);", "(u16)R[1]") };
                    let g = near(t.unwrap().1);
                    match m {
                        M::Loop => format!("{dec}if({v}){{{g}}}"),
                        M::Loope => format!("{dec}if({v}&&f.zf){{{g}}}"),
                        M::Loopne => format!("{dec}if({v}&&!f.zf){{{g}}}"),
                        _ => format!("if(!{v}){{{g}}}"),
                    }
                }
                _ if i.flow_control() == FlowControl::ConditionalBranch => format!("if({}){{{}}}", em.cond_of(i.condition_code()), near(t.unwrap().1)),
                _ => {
                    let mut b = em.insn(i, &empty, &none, u64::MAX);
                    // a divide error is interrupt 0, which returns to the instruction (or where its handler says)
                    if matches!(m, M::Div | M::Idiv) { b = b.replace(&format!("rt_trap(0x{ip:x});"), &format!("{{c->jf=f;d16_int(c,0,0x{ip:x});return;}}")); }
                    b
                }
            };
            PATCH.with(|p| p.set([0; 4]));
            // (a field counts as read when the C reads its place)
            let read: Vec<(u64, u64)> = [(patch[0], patch[1]), (patch[2], patch[3]), (selector.max(2) - 2, 2), (selector, 2)].into_iter().filter(|(at, n)| *at != 0 && *n != 0 && body.contains(&code_at(*at))).collect();
            let fixed: Vec<u32> = written.iter().copied().filter(|b| !read.iter().any(|(at, n)| (*at..at + n).contains(&u64::from(ip + b)))).collect();
            if !fixed.is_empty() {
                eprintln!("dos16: the code at {cs:x}:{ip:x} ({i}) is written over where it is not read from memory: the program stops there if it has changed");
                let changed: Vec<String> = fixed.iter().map(|b| format!("M8({})!=0x{:x}", code_at(u64::from(ip + b)), self.u.bytes[(a + b) as usize])).collect();
                writeln!(s, "if({})d16_changed(c,0x{ip:x});", changed.join("||")).unwrap();
            }
            if (i.rflags_modified() != 0 && em.lazy.is_none_or(|l| l.ip != u64::from(ip))) || i.flow_control() == FlowControl::Call { em.lazy = None; }
            if !body.is_empty() { writeln!(s, "{body}").unwrap(); }
            prev = (goes_on(i) && !ends(i, before.as_ref())).then_some(next);
            before = Some(*i);
        }
        if let Some(p) = prev { writeln!(s, "{}", go(p)).unwrap(); }
        s.push_str("}\n");
        CODE.with(|c| c.set(None));
        (s, resumes)
    }
}

/// Lifts the program, with the Miles drivers it is told of, into `out` (and out_1.c ...): f_<unit><cs><ip> each, the
/// runtime's table of where the code can be entered, and what tells a driver in memory from another
pub fn lift(exe: &std::path::Path, out: &str, args: &[String]) -> Result<(), String> {
    let data = std::fs::read(exe).map_err(|e| e.to_string())?;
    let p = load(&data)?;
    let mut hints = Vec::new();
    for (k, _) in args.iter().enumerate().filter(|(_, a)| *a == "--entry") {
        // a recipe's [code] entries: CS (from the program's first paragraph) in the high half, IP in the low one
        let v = u32::from_str_radix(args.get(k + 1).ok_or("--entry <hex>")?.trim_start_matches("0x"), 16).map_err(|e| format!("--entry: {e}"))?;
        hints.push(((v >> 16) + LOAD, v & 0xFFFF));
    }
    let start = (u32::from(p.cs) + LOAD) << 16 | u32::from(p.ip);
    let sum = p.image.iter().fold(0x811C_9DC5u32, |h, b| (h ^ u32::from(*b)).wrapping_mul(0x0100_0193));
    let mut units = vec![Unit { name: exe.file_name().unwrap().to_string_lossy().into_owned(), bytes: p.image.clone(), base: Some(LOAD << 4), seeds: vec![start], head: 0 }];
    // --load <file>=<name>: the drivers it loads (a recipe's [code] load; the player's setup may name any of a dozen)
    for (k, _) in args.iter().enumerate().filter(|(_, a)| *a == "--load") {
        let (host, name) = args.get(k + 1).and_then(|a| a.split_once('=')).ok_or("--load <file>=<name>")?;
        let d = std::fs::read(host).map_err(|e| format!("{host}: {e}"))?;
        let (seeds, head) = miles_driver(&d).ok_or(format!("{name}: not a Miles sound driver (AIL 2, *.ADV), the only code a real-mode program is known to load"))?;
        units.push(Unit { name: name.to_string(), bytes: d, base: None, seeds, head: head.min(HEAD) });
    }
    DOS.with(|d| d.set(true));
    let mut known: Vec<Known> = units.iter().enumerate().map(|(n, u)| discover(u, &p.relocs, if n == 0 { &hints } else { &[] })).collect();
    // (what is called and is no code: the runtime says so when the program gets there)
    for k in &mut known { let code = &k.code; k.entries.retain(|e| code.contains_key(e)); }
    for (cs, ip) in hints.iter().filter(|h| !known[0].code.contains_key(h)) { eprintln!("dos16: [code] entries 0x{:04x}{ip:04x}: no instruction there", cs - LOAD); }
    let img = Image { bits: 32, base: 0, entry: 0, sections: Vec::new(), raw: Vec::new(), dirs: Vec::new(), stack_reserve: 0, fixed: true, orig_base: 0, text: Vec::new(), pdata: BTreeMap::new(), unwind: BTreeMap::new(),
        imports: Vec::new(), relocs: Vec::new(), size: 0, is_dll: false, exports: Vec::new(), ranges: Vec::new(), elf: false, seeds: Vec::new(), moved: Vec::new(), patched: BTreeSet::new(), jumps: BTreeMap::new(), ordered: BTreeSet::new(),
        ps5: false, reloc_values: Vec::new(), dos: true, dos_fixups: Vec::new(), dos_stack: 0 };
    let (none, bound) = (BTreeSet::new(), BTreeMap::new());
    let mut em = Emit { bound: &bound, trace_pc: args.iter().any(|a| a == "--trace-pc"), img: &img, unimpl: BTreeMap::new(), avx: 0, unresolved: 0, cut: &none, flags_in: &none, counted: BTreeSet::new(), unresolved_at: BTreeSet::new(),
        pointer_jumps: BTreeSet::new(), in_order: [0; 2], rare: None, again: [0; 3], lazy: None };
    let parts: usize = args.iter().position(|a| a == "--split").and_then(|i| args.get(i + 1)).and_then(|n| n.parse().ok()).unwrap_or(1).max(1);
    let header = "#define LIFTED_CODE 1\n#define GUEST_BITS 32\n#include \"dos/real.h\"\n";
    let mut bodies = vec![String::new(); parts];
    let mut table: BTreeSet<u64> = BTreeSet::new();
    let mut enter: BTreeMap<u64, (u64, bool)> = BTreeMap::new();   // an address: the function that has it, and whether it is its start
    let mut total = 0;
    let count: usize = known.iter().map(|k| k.entries.len()).sum();
    for (n, u) in units.iter().enumerate() {
        let unit = Unit16 { n, u, k: &known[n], patched: patches(u, &known[n]) };
        for &(cs, ip) in &known[n].entries {
            let me = key(n, cs, ip);
            let (c, resumes) = unit.func(&mut em, cs, ip);
            bodies[table.len() * parts / count.max(1)].push_str(&c);
            table.insert(me);
            enter.insert(me, (me, true));
            for r in resumes { enter.entry(key(n, cs, r)).or_insert((me, false)); }
        }
        total += known[n].code.len();
        let gaps = known[n].cover.iter().filter(|c| **c != 0).count();
        eprintln!("dos16: {}: {} functions, {} instructions, {gaps} of {} bytes, {} fields written over, {} places that are no code", u.name, known[n].entries.len(), known[n].code.len(), u.bytes.len(), unit.patched.len(), known[n].invalid.len());
    }
    let mut t = String::from("const D16Entry d16_entries[]={\n");
    for (at, (f, start)) in &enter { writeln!(t, "{{0x{at:x}ull,f_{f:x},{}}},", u8::from(!start)).unwrap(); }
    writeln!(t, "}};const unsigned d16_entry_count={};", enter.len()).unwrap();
    writeln!(t, "const D16Unit d16_units[]={{{}{{0}}}};const unsigned d16_unit_count={};", units[1..].iter().map(|u| format!("{{\"{}\",{},{},{{{}}}}},", u.name, u.bytes.len(), u.head, u.bytes.iter().take(u.head).map(|b| b.to_string()).collect::<Vec<_>>().join(","))).collect::<String>(), units.len() - 1).unwrap();
    writeln!(t, "const D16Def rt_dos16={{0x{:x},0x{:x},0x{:x},0x{:x},0x{:x},0x{sum:x}}};", u32::from(p.cs) + LOAD, p.ip, u32::from(p.ss) + LOAD, p.sp, p.image.len()).unwrap();
    // what the shared parts of the runtime look for (rt/core.c, rt/dos/start.c): no function by address, no fixups, no blobs
    t.push_str("const unsigned fn_count=0;const u64 fn_addrs[]={0};void(*const fn_ptrs[])(Cpu*)={0};\n#include \"modules.h\"\nstatic const ModuleSection secs_0[]={{0}};static const u64 relocs_0[]={0};\n");
    writeln!(t, "const ModuleDef rt_modules[]={{{{\"{}\",0x100000ull,0x100000ull,0x10000ull,0,0,0,0,0,0,0,0,secs_0,0,relocs_0,0,0,0}}}};const unsigned rt_module_count=1;", units[0].name).unwrap();
    t.push_str("const u64 import_base=0;const unsigned import_count=0;const u32 rt_dos_fixups[]={0};const unsigned rt_dos_fixup_count=0;const u32 rt_dos_stack=0;const u32 rt_dos_blobs[]={0};const unsigned rt_dos_blob_count=0;const unsigned char rt_dos_blob_heads[][64]={{0}};\nconst u64 import_slots[]={0};const u64 import_targets[]={0};\nconst char*const import_names[]={0};\n");
    bodies[0].push_str(&t);
    let stem = out.strip_suffix(".c").unwrap_or(out);
    let write = |path: &str, text: &str| -> Result<(), String> {
        if std::fs::read(path).map(|old| old != text.as_bytes()).unwrap_or(true) { std::fs::write(path, text).map_err(|e| format!("{path}: {e}"))?; }
        Ok(())
    };
    for (k, b) in bodies.iter().enumerate() {
        let text = format!("{header}{}{b}", declarations(b, &table));
        write(&if k == 0 { out.to_string() } else { format!("{stem}_{k}.c") }, &text)?;
    }
    for k in parts..64 { let _ = std::fs::remove_file(format!("{stem}_{k}.c")); let _ = std::fs::remove_file(format!("{stem}_{k}.c.o")); }
    // (the first megabyte and the 64 KiB above it are the guest's: the runtime's data goes after)
    write(&format!("{stem}.env"), "GUEST_BITS=32\nIMAGE_LOW=0x100000\nIMAGE_HIGH=0x110000\nFIXED_BASE=1\nOS=dos\n")?;
    eprintln!("lifted {} functions in a real-mode DOS program and {} drivers, {total} instructions", table.len(), units.len() - 1);
    let missing: u32 = em.unimpl.values().sum();
    eprintln!("not lifted yet: {missing} instructions{}", em.unimpl.iter().map(|(m, n)| format!(" {m} {n}")).collect::<String>());
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    /// An MZ program of `code` at its first paragraph
    fn mz(code: &[u8]) -> Vec<u8> {
        let mut d = vec![0u8; 0x40];
        let n = d.len() + code.len();
        for (at, v) in [(0, 0x5A4Du16), (2, (n % 512) as u16), (4, n.div_ceil(512) as u16), (8, 4), (0x10, 0x100), (0x18, 0x40)] { d[at..at + 2].copy_from_slice(&v.to_le_bytes()); }
        d.extend(code);
        d
    }
    #[test]
    fn an_mz_program_is_told_from_the_formats_behind_a_stub() {
        assert!(is_mz16(&mz(&[0xCB])));
        let mut pe = mz(&[0; 0x40]); pe[0x3C] = 0x40; pe[0x40..0x42].copy_from_slice(b"PE");
        assert!(!is_mz16(&pe));
        pe[0x18] = 0x1C;   // (Windows does not look at it)
        assert!(!is_mz16(&pe));
    }
    #[test]
    fn a_relocation_named_twice_is_moved_twice() {
        let mut d = mz(&[0; 8]); d[8] = 5; d[6] = 2; d.splice(0x40..0x40, [2, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]); d[2] += 16;
        assert_eq!(load(&d).unwrap().image, [0, 0, 0x20, 2, 0, 0, 0, 0]);
    }
    #[test]
    fn a_gap_in_the_first_paragraph_of_a_program_with_relocations() {
        // call 6; jmp 9 | 6: ret | 7: inc ax; ret | 9: mov ax,<relocated>; retf
        let p = load(&mz(&[0xE8, 3, 0, 0xE9, 3, 0, 0xC3, 0x40, 0xC3, 0xB8, 0, 0, 0xCB])).unwrap();
        let u = Unit { name: String::new(), bytes: p.image, base: Some(LOAD << 4), seeds: vec![LOAD << 16], head: 0 };
        assert!(discover(&u, &BTreeSet::from([10]), &[]).entries.contains(&(LOAD, 7)));
    }
    #[test]
    fn a_case_the_one_before_falls_into_can_be_entered() {
        // jmp cs:[bx+0Ah] | 5: inc ax; inc ax | 7: inc cx; retf | the table: 5, 6
        let p = load(&mz(&[0x2E, 0xFF, 0xA7, 0x0A, 0, 0x40, 0x40, 0x41, 0xCB, 0x90, 5, 0, 6, 0])).unwrap();
        let u = Unit { name: String::new(), bytes: p.image, base: Some(LOAD << 4), seeds: vec![LOAD << 16], head: 0 };
        let k = discover(&u, &p.relocs, &[(LOAD, 5)]);
        assert!(k.cases.contains(&(LOAD, 6)) && k.entries.contains(&(LOAD, 5)));
    }
    #[test]
    fn a_routine_only_a_table_names_is_found_after_the_one_before_it() {
        // call 4; retf | 4: ret | 5: inc ax; ret (nothing shown calls it) | data no code has
        let p = load(&mz(&[0xE8, 0x01, 0x00, 0xCB, 0xC3, 0x40, 0xC3])).unwrap();
        let u = Unit { name: String::new(), bytes: p.image, base: Some(LOAD << 4), seeds: vec![LOAD << 16], head: 0 };
        // (a gap is looked at below the last code known: the entry's own end)
        let k = discover(&u, &p.relocs, &[(LOAD, 6)]);
        assert!(k.entries.contains(&(LOAD, 4)) && k.entries.contains(&(LOAD, 5)));
    }
}
