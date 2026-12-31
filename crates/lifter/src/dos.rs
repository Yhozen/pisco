// SPDX-License-Identifier: GPL-2.0-or-later
//! A DOS app: a 32-bit protected-mode program in the Linear Executable format (LE) behind a DOS extender's stub
//! (DOS/4GW, CauseWay, DOS/32A: an MZ program whose header's offset 0x3C points at the LE header), as Watcom C/C++
//! linked them in the 1990s. The extender itself is not run: the runtime (rt/dos/) is the extender and DOS. The
//! objects (code, data, stack) are the sections; they are moved up by `DOS_SHIFT` so that the first megabyte (the
//! interrupt table, the BIOS's data, conventional memory, the VGA's frame buffer at 0xA0000) is the guest's, as a
//! flat-model extender maps it. The fixups (LE's relocations) are applied here: the file holds 0 where they go, so
//! the image keeps every value (`dos_fixups`) and the runtime writes them.
//! The format is IBM's (the "LX - Linear eXecutable Module Format Description"), whose LE subset Watcom documents.
use super::*;

/// Where the objects go: their link addresses plus this (Watcom links the first at 0x10000).
pub const DOS_SHIFT: u64 = 0x10_0000;
/// The selectors the runtime's DOS extender gives a flat program (rt/dos/dos.h says the same).
pub const SEL_CODE: u64 = 0x08;
pub const SEL_DATA: u64 = 0x10;

/// Where the LE program starts in the file: its own MZ header, which its data pages count from. 0 for a program behind
/// a stub; after the extender for one it is bound to (DOS/4GW Professional: Duke Nukem 3D): the extender's MZ image,
/// then its modules (`BW`, DOS/16M's format), each naming the place of the next one at 0x1C, the last the program.
pub fn le_start(data: &[u8]) -> Option<usize> {
    let u16at = |p: usize| data.get(p..p.checked_add(2)?).map(|b| u16::from_le_bytes([b[0], b[1]]) as usize);
    let u32at = |p: usize| data.get(p..p.checked_add(4)?).map(|b| u32::from_le_bytes(b.try_into().unwrap()) as usize);
    let le = |mz: usize| -> Option<bool> { let o = mz.checked_add(u32at(mz.checked_add(0x3C)?)?)?; Some(data.get(o..o.checked_add(4)?)? == b"LE\0\0") };
    if !data.starts_with(b"MZ") { return None; }
    if le(0) == Some(true) { return Some(0); }
    // the end of the extender's MZ image: its 512-byte pages, and the bytes used of the last (0: all of it)
    let (last, pages) = (u16at(2)?, u16at(4)?);
    let mut at = if last == 0 { pages * 512 } else { pages.checked_sub(1)? * 512 + last };
    loop {
        match data.get(at..at.checked_add(2)?)? {
            b"MZ" => return if le(at) == Some(true) { Some(at) } else { None },
            b"BW" => { let next = u32at(at + 0x1C)?; if next <= at { return None; } at = next; }
            _ => return None,
        }
    }
}

impl Image {
    pub fn from_le(data: &[u8]) -> Result<Image, String> {
        DOS.with(|d| d.set(true)); // (what `odd` takes for code here)
        let start = le_start(data).ok_or("not an LE program")?;
        let data = &data[start..];
        let o = u32::from_le_bytes(data[0x3C..0x40].try_into().unwrap()) as usize;
        let u8at = |p: usize| -> Result<u8, String> { data.get(p).copied().ok_or_else(|| "the file ends early".to_string()) };
        let u16at = |p: usize| -> Result<u16, String> { data.get(p..p + 2).map(|b| u16::from_le_bytes([b[0], b[1]])).ok_or_else(|| "the file ends early".to_string()) };
        let u32at = |p: usize| -> Result<u32, String> { data.get(p..p + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap())).ok_or_else(|| "the file ends early".to_string()) };
        let h = |off: usize| u32at(o + off).map(|v| v as usize);
        if u16at(o + 8)? < 2 { return Err("an LE program for a 286".into()); }
        let (npages, eip_obj, eip, esp_obj, esp, page_size, last_page) = (h(0x14)?, h(0x18)?, h(0x1C)?, h(0x20)?, h(0x24)?, h(0x28)?, h(0x2C)?);
        let (obj_tab, nobj, page_tab, fix_pages, fix_recs, data_pages) = (o + h(0x40)?, h(0x44)?, o + h(0x48)?, o + h(0x68)?, o + h(0x6C)?, h(0x80)?);
        if h(0x74)? != 0 { return Err("an LE program that imports from other modules".into()); }
        // objects: (link address, virtual size, flags, first page index (1-based), pages)
        let mut objs = Vec::new();
        for k in 0..nobj {
            let p = obj_tab + 24 * k;
            objs.push((u32at(p + 4)? as u64, u32at(p)? as u64, u32at(p + 8)?, u32at(p + 12)? as usize, u32at(p + 16)? as usize));
        }
        // a page's place in the file (LE: the page table's entries number the pages in the file, from 1)
        let page_file = |idx: usize| -> Result<(usize, usize), String> {
            let e = page_tab + 4 * (idx - 1);
            let num = (usize::from(u8at(e)?) << 16) | (usize::from(u8at(e + 1)?) << 8) | usize::from(u8at(e + 2)?);
            if u8at(e + 3)? != 0 { return Err(format!("page {idx} is not a plain page (flags {:x})", u8at(e + 3)?)); }
            let len = if num == npages { last_page } else { page_size };
            Ok((data_pages + (num - 1) * page_size, len))
        };
        let (mut sections, mut raw, mut text) = (Vec::new(), Vec::new(), Vec::new());
        // page index -> (object, offset of the page in the object)
        let mut page_obj = BTreeMap::new();
        for (k, &(va, vsize, fl, first, n)) in objs.iter().enumerate() {
            let mut bytes = Vec::new();
            let mut file_start = None;
            for p in 0..n {
                let (off, len) = page_file(first + p)?;
                if let Some(s) = file_start { if s + bytes.len() != off { return Err(format!("object {} is not contiguous in the file", k + 1)); } } else { file_start = Some(off); }
                bytes.resize(p * page_size, 0);
                bytes.extend_from_slice(data.get(off..off + len).ok_or("a page reaches past the end of the file")?);
                page_obj.insert(first + p, (k, p * page_size));
            }
            bytes.truncate(vsize as usize);
            sections.push((va + DOS_SHIFT, bytes, vsize.max(1)));
            raw.push((start + file_start.unwrap_or(0)) as u64);
            if fl & 4 != 0 { text.push((va + DOS_SHIFT, va + DOS_SHIFT + vsize)); }
        }
        let obj_va = |n: usize| -> Result<u64, String> { objs.get(n.wrapping_sub(1)).map(|o| o.0 + DOS_SHIFT).ok_or_else(|| format!("a fixup to object {n}, which is not there")) };
        // the fixups, page by page
        let mut fixups: Vec<(u64, u64, u8)> = Vec::new();
        // calls and jumps from code into an object that is not marked executable: assembler modules Watcom links into
        // a data object (Daggerfall's timer and keyboard handlers) are code all the same
        let mut code_in_data: Vec<u64> = Vec::new();
        let mut relative: BTreeSet<u64> = BTreeSet::new();
        let mut offsets_in_data: Vec<u64> = Vec::new();
        for page in 1..=npages {
            let (start, end) = (u32at(fix_pages + 4 * (page - 1))? as usize, u32at(fix_pages + 4 * page)? as usize);
            let Some(&(k, page_off)) = page_obj.get(&page) else { continue };
            let page_va = objs[k].0 + DOS_SHIFT + page_off as u64;
            let mut p = fix_recs + start;
            while p < fix_recs + end {
                let (src, fl) = (u8at(p)?, u8at(p + 1)?);
                p += 2;
                let list = src & 0x10 != 0;
                if src & 0x20 != 0 { return Err("a 16:16 alias fixup".into()); }
                let (count, mut offs) = if list { let n = u8at(p)? as usize; p += 1; (n, Vec::new()) } else { let s = u16at(p)? as i16; p += 2; (1, vec![s]) };
                if fl & 3 != 0 { return Err(format!("a fixup to an import or an entry (flags {fl:x})")); }
                let obj = if fl & 0x40 != 0 { let v = u16at(p)? as usize; p += 2; v } else { let v = u8at(p)? as usize; p += 1; v };
                let kind = src & 0xF;
                let target_off = if kind == 2 { 0 } else if fl & 0x10 != 0 { let v = u32at(p)? as u64; p += 4; v } else { let v = u16at(p)? as u64; p += 2; v };
                if fl & 4 != 0 { return Err("an additive fixup".into()); }
                if list { for _ in 0..count { offs.push(u16at(p)? as i16); p += 2; } }
                let target = obj_va(obj)? + target_off;
                let sel = if objs[obj - 1].2 & 4 != 0 { SEL_CODE } else { SEL_DATA };
                for s in offs {
                    let at = (page_va as i64 + i64::from(s)) as u64;
                    match kind {
                        7 => { fixups.push((at, target & 0xFFFF_FFFF, 4)); if objs[obj - 1].2 & 4 == 0 { offsets_in_data.push(target); } }
                        8 => {
                            fixups.push((at, target.wrapping_sub(at + 4) & 0xFFFF_FFFF, 4));
                            relative.insert(at);
                            if objs[k].2 & 4 != 0 && objs[obj - 1].2 & 4 == 0 { code_in_data.push(target); }
                        }
                        2 => fixups.push((at, sel, 2)),
                        5 => fixups.push((at, target & 0xFFFF, 2)),
                        6 => { fixups.push((at, target & 0xFFFF_FFFF, 4)); fixups.push((at + 4, sel, 2)); }
                        t => return Err(format!("fixup type {t} not supported")),
                    }
                }
            }
        }
        // a fixup across a page boundary is listed for both pages: once is enough
        fixups.sort();
        fixups.dedup();
        let base = sections.iter().map(|s| s.0).min().ok_or("no objects")?;
        let size = ((sections.iter().map(|s| s.0 + s.2).max().unwrap() + 0xFFFF) & !0xFFFF) - base;
        let entry = obj_va(eip_obj)? + eip as u64;
        let mut img = Image { bits: 32, base, entry, sections, text, pdata: BTreeMap::new(), unwind: BTreeMap::new(), imports: Vec::new(), relocs: Vec::new(), raw, orig_base: base,
            dirs: Vec::new(), stack_reserve: 1 << 20, fixed: true, size, is_dll: false, exports: Vec::new(), ranges: vec![(base, base + size)], elf: false, seeds: Vec::new(), moved: Vec::new(), jumps: BTreeMap::new(), ordered: BTreeSet::new(),
            ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: true, dos_fixups: Vec::new(), dos_stack: obj_va(esp_obj)? + esp as u64 };
        for &(at, v, w) in &fixups {
            if let Some((a, d, _)) = img.sections.iter_mut().find(|(a, d, _)| at >= *a && at + u64::from(w) <= *a + d.len() as u64) {
                let o = (at - *a) as usize;
                d[o..o + w as usize].copy_from_slice(&v.to_le_bytes()[..w as usize]);
            }
            if w == 4 && v != 0 && !relative.contains(&at) && (v as u64) >= base && (v as u64) < base + size { img.relocs.push(at); }
        }
        img.dos_fixups = fixups;
        // and the handlers such a module installs (`mov edx,offset handler` for int 21h 25h) or keeps in a table: an
        // offset into a data object right after the padding TASM aligns code with (`xchg ebx,ebx`, `nop`) or after a
        // return, if what is there decodes as code up to a return
        let mut code_in_data = code_in_data;
        offsets_in_data.sort(); offsets_in_data.dedup();
        // (not one inside an instruction of the code these reach: that is a field the program writes, self-modifying code)
        let all: Vec<u64> = code_in_data.iter().chain(&offsets_in_data).copied().collect();
        let hard = img.flood(&all);
        let inside = |t: u64| hard.range(..t).next_back().is_some_and(|(_, &e)| t < e);
        let hooks = img.called_through_fields(&all, entry, &offsets_in_data);
        for &t in &offsets_in_data {
            if inside(t) && !hooks.contains(&t) { continue; }
            let Some(sec) = img.sections.iter().find(|(a, d, _)| t >= *a + 2 && t < *a + d.len() as u64) else { continue };
            let o = (t - sec.0) as usize;
            // (or right after a jump or a return found in that code: a routine the program reaches only through a pointer
            // it stores, `mov [hook], offset routine`, Daggerfall's 0x258864 after a `jmp short`)
            let after_jump = hard.range(..t).next_back().is_some_and(|(&s, &e)| e == t && s >= sec.0 && {
                let i = iced_x86::Decoder::with_ip(32, &sec.1[(s - sec.0) as usize..], s, iced_x86::DecoderOptions::NONE).decode();
                matches!(i.flow_control(), iced_x86::FlowControl::UnconditionalBranch | iced_x86::FlowControl::Return | iced_x86::FlowControl::IndirectBranch)
            });
            let padded = after_jump || (sec.1[o - 2] == 0x87 && sec.1[o - 1] == 0xDB) || matches!(sec.1[o - 1], 0x90 | 0xC3 | 0xCF | 0xCB);
            if (padded || hooks.contains(&t)) && decodes_to_return(&sec.1[o..], t) { code_in_data.push(t); }
        }
        img.code_in_data(&code_in_data);
        img.stores_into_code(entry);
        Ok(img)
    }

    /// Those of `offsets` that the code reached from `starts` and `entry` stores in a field it also calls or jumps through
    /// (`mov [esi+3Ch], offset routine`, `call [esi+3Ch]`: Daggerfall's texture mappers): routines, whatever is before
    /// them. Theirs is a table of words, which read as code has an instruction over the routine's first byte.
    fn called_through_fields(&self, starts: &[u64], entry: u64, offsets: &[u64]) -> BTreeSet<u64> {
        use iced_x86::{Decoder, DecoderOptions, FlowControl, Mnemonic, OpKind};
        let (mut stored, mut called) = (BTreeSet::new(), BTreeSet::new());
        for (&ip, _) in &self.flood(&starts.iter().copied().chain([entry]).collect::<Vec<_>>()) {
            let Some((a, d, _)) = self.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) else { continue };
            let i = Decoder::with_ip(32, &d[(ip - a) as usize..], ip, DecoderOptions::NONE).decode();
            if i.op_count() == 0 || i.op0_kind() != OpKind::Memory || i.memory_index() != Register::None { continue; }
            if matches!(i.memory_base(), Register::EBP | Register::ESP) { continue; }   // a routine's own variable: another's has the same place
            let field = (i.memory_base() as u32, i.memory_displacement32());
            if i.mnemonic() == Mnemonic::Mov && i.op1_kind() == OpKind::Immediate32 {
                let t = u64::from(i.immediate32());
                if offsets.binary_search(&t).is_ok() { stored.insert((field, t)); }
            } else if matches!(i.flow_control(), FlowControl::IndirectCall | FlowControl::IndirectBranch) {
                called.insert(field);
            }
        }
        stored.into_iter().filter(|(f, _)| called.contains(f)).map(|(_, t)| t).collect()
    }

    /// Self-modifying code in the code objects (the Build engine's A.ASM: its texture-mapping loops hold their shift
    /// counts, strides and addresses as immediates and displacements, written before each run): an instruction that
    /// writes memory at a fixup's target in the program's code writes over the instructions there, every byte of its
    /// width. main.rs reads a field (a displacement, an immediate) from memory where the instruction runs (PATCH), and
    /// compares any other written byte with what it lifted: the app stops where the program made another instruction.
    fn stores_into_code(&mut self, entry: u64) {
        use iced_x86::{Decoder, DecoderOptions, InstructionInfoFactory, OpAccess, OpKind};
        let code: Vec<(u64, u64)> = self.text.clone();
        let in_code = |a: u64| code.iter().any(|&(lo, hi)| a >= lo && a < hi);
        let targets: BTreeMap<u64, u64> = self.dos_fixups.iter().filter(|&&(at, v, w)| w == 4 && in_code(v) && self.relocs.binary_search(&at).is_ok()).map(|&(at, v, _)| (at, v)).collect();
        // (every address of code a fixup holds starts code here, a written field's too: what those decode to can only add
        // a field that is read from memory without need)
        let starts: Vec<u64> = targets.values().copied().chain([entry]).collect();
        let seen = self.flood(&starts);
        let mut info = InstructionInfoFactory::new();
        let mut found: BTreeSet<u64> = BTreeSet::new();   // where the stores begin
        let mut bytes: BTreeSet<u64> = BTreeSet::new();   // every byte they write
        let mut data: BTreeSet<u64> = BTreeSet::new();    // what instructions read or write at a fixup's target: no code by that
        let mut loaded: BTreeSet<u64> = BTreeSet::new();  // what a register is loaded with, and nothing found written through it
        for (&at, &v) in &targets {
            // the instructions whose displacement is this fixup
            for (&ip, _) in seen.range(at.saturating_sub(11)..at) {
                let Some((a, d, _)) = self.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) else { continue };
                let mut dec = Decoder::with_ip(32, &d[(ip - a) as usize..], ip, DecoderOptions::NONE);
                let i = dec.decode();
                let co = dec.get_constant_offsets(&i);
                if !co.has_displacement() || ip + co.displacement_offset() as u64 != at || !(0..i.op_count()).any(|k| i.op_kind(k) == OpKind::Memory) { continue; }
                if i.mnemonic() != iced_x86::Mnemonic::Lea { data.insert(at); }
                let Some(size) = info.info(&i).used_memory().iter().filter(|m| m.displacement() as u32 == v as u32
                    && matches!(m.access(), OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite)).map(|m| m.memory_size().size()).max() else { continue };
                found.insert(v);
                bytes.extend((0..size.max(1) as u64).map(|k| v + k));
                // (`mov byte [code], n`: the values the program writes there, for a byte that is no field: `variants`)
                if i.mnemonic() == iced_x86::Mnemonic::Mov && co.has_immediate() && i.memory_base() == iced_x86::Register::None && i.memory_index() == iced_x86::Register::None {
                    let mut written = WRITTEN.lock().unwrap();
                    for (k, b) in i.immediate(1).to_le_bytes().iter().take(i.memory_size().size()).enumerate() { written.entry(v + k as u64).or_default().insert(*b); }
                }
            }
        }
        // the same with the address in a register first, by mov or lea (Apogee's sound library: `mov eax, offset field`,
        // `mov [eax], ebx`):
        // what is written through the register in the 8 instructions that follow, up to a branch, its next value, or
        // a change that is no constant. A store further on, by a string instruction, or with an index (of which only the
        // address without it is known) is not found: the linked code runs there, and SW_SMC=1 (rt/dos/start.c) shows the bytes that changed
        for (&at, &v) in &targets {
            let Some((&ip, _)) = seen.range(..at).next_back() else { continue };
            let Some((a, d, _)) = self.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) else { continue };
            let mut dec = Decoder::with_ip(32, &d[(ip - a) as usize..], ip, DecoderOptions::NONE);
            let i = dec.decode();
            let reg = i.op0_register();
            let loads = i.mnemonic() == iced_x86::Mnemonic::Mov && i.op0_kind() == OpKind::Register && i.op1_kind() == OpKind::Immediate32 && i.immediate32() == v as u32
                || i.mnemonic() == iced_x86::Mnemonic::Lea && i.memory_base() == iced_x86::Register::None && i.memory_index() == iced_x86::Register::None && i.memory_displacement32() == v as u32;
            if !loads || !reg.is_gpr32() { continue; }
            let address = v;
            let mut v = v;   // the register's value
            let mut stored = false;
            for _ in 0..8 {
                use iced_x86::Mnemonic as M;
                let j = dec.decode();
                if j.is_invalid() || j.flow_control() != iced_x86::FlowControl::Next { break; }
                let used = info.info(&j);
                for m in used.used_memory() {
                    if m.base() == reg && m.index() == iced_x86::Register::None && matches!(m.access(), OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite) {
                        let to = v.wrapping_add(m.displacement()) & 0xFFFF_FFFF;
                        if !in_code(to) || matches!(j.mnemonic(), M::Stosb | M::Stosw | M::Stosd | M::Movsb | M::Movsw | M::Movsd) { continue; }
                        found.insert(to);
                        stored = true;
                        bytes.extend((0..m.memory_size().size().max(1) as u64).map(|k| to + k));
                    }
                }
                if used.used_registers().iter().any(|r| r.register().full_register32() == reg && r.access() != OpAccess::Read && r.access() != OpAccess::CondRead) {
                    let by = match j.mnemonic() {
                        M::Inc => 1, M::Dec => -1,
                        M::Add if j.op1_kind() != OpKind::Register && j.op1_kind() != OpKind::Memory => j.immediate(1) as i32 as i64,
                        M::Sub if j.op1_kind() != OpKind::Register && j.op1_kind() != OpKind::Memory => -(j.immediate(1) as i32 as i64),
                        M::Lea if j.memory_base() == reg && j.memory_index() == iced_x86::Register::None => j.memory_displacement32() as i32 as i64,
                        _ => break,
                    };
                    if j.op0_kind() != OpKind::Register || j.op0_register() != reg { break; }
                    v = v.wrapping_add(by as u64) & 0xFFFF_FFFF;
                }
            }
            if !stored { loaded.insert(address); }
        }
        if found.is_empty() { return; }
        eprintln!("self-modifying code in the code objects: {} places written by their address", found.len());
        // those inside an instruction of the code the other addresses reach are no entries: what they decode to is no
        // code. (An address some instruction reads or writes is data's: a variable before a routine is no code either.
        // And a written place whose address the program loads for something else than to write there may be a routine's
        // first byte: it is looked at as any other address)
        let others: Vec<u64> = targets.iter().filter(|&(at, v)| !data.contains(at) && !found.contains(v)).map(|(_, &v)| v).chain([entry]).collect();
        let code = self.flood(&others);
        let (doubted, fields): (Vec<u64>, Vec<u64>) = found.iter().copied().filter(|&v| code.range(..v).next_back().is_some_and(|(_, &e)| v < e)).partition(|v| loaded.contains(v));
        FIELDS.lock().unwrap().extend(fields);
        DOUBTED.lock().unwrap().extend(doubted);
        self.patched.extend(bytes);
    }

    /// The code reached from `starts` (in a data object): followed through its branches and calls, and what it spans
    /// made code (`text`), the starts entry points.
    fn code_in_data(&mut self, starts: &[u64]) {
        let seen = self.flood(starts);
        self.code_spans(starts, seen);
    }
    /// The instructions reached from `starts`, followed through branches and calls: instruction -> its end
    fn flood(&self, starts: &[u64]) -> BTreeMap<u64, u64> {
        use iced_x86::{Decoder, DecoderOptions, FlowControl};
        let mut seen: BTreeMap<u64, u64> = BTreeMap::new(); // instruction -> its end
        let mut work: Vec<u64> = starts.to_vec();
        while let Some(mut ip) = work.pop() {
            let Some((a, d, _)) = self.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) else { continue };
            let a = *a;
            loop {
                if seen.contains_key(&ip) || ip < a || ip >= a + d.len() as u64 { break; }
                let mut dec = Decoder::with_ip(32, &d[(ip - a) as usize..], ip, DecoderOptions::NONE);
                let i = dec.decode();
                if i.is_invalid() { break; }
                seen.insert(ip, i.next_ip());
                match i.flow_control() {
                    FlowControl::Next | FlowControl::Interrupt | FlowControl::IndirectCall => {}
                    FlowControl::ConditionalBranch | FlowControl::Call => { if matches!(i.op0_kind(), iced_x86::OpKind::NearBranch32 | iced_x86::OpKind::NearBranch16) { work.push(i.near_branch_target()); } }
                    FlowControl::UnconditionalBranch => { if i.is_jmp_short_or_near() { work.push(i.near_branch_target()); } break; }
                    _ => break,
                }
                ip = i.next_ip();
            }
        }
        seen
    }
    fn code_spans(&mut self, starts: &[u64], seen: BTreeMap<u64, u64>) {
        // the spans, joined across small gaps (alignment between routines)
        let mut spans: Vec<(u64, u64)> = Vec::new();
        for (&s, &e) in &seen {
            match spans.last_mut() { Some(l) if s <= l.1 + 16 => l.1 = l.1.max(e), _ => spans.push((s, e)) }
        }
        let n: u64 = spans.iter().map(|(s, e)| e - s).sum();
        // self-modifying code (Daggerfall's TASM blitters write their strides and offsets into their own instructions,
        // over placeholders such as 100000): a fixup's target inside an instruction found here is a field the program
        // writes, read from memory where the instruction runs (main.rs PATCH)
        let insn_starts: Vec<u64> = seen.keys().copied().collect();
        let mut opcodes = 0;
        for &(at, v, w) in &self.dos_fixups {
            if w != 4 || self.relocs.binary_search(&at).is_err() { continue; }
            let k = insn_starts.partition_point(|&s| s <= v);
            if k == 0 { continue; }
            let s = insn_starts[k - 1];
            if v < seen[&s] {
                if v > s { self.patched.insert(v); } else { opcodes += 1; }
            }
        }
        // and the fields with no fixup that hold a placeholder: a value (not an address in the image, not a small
        // constant) that many instructions of this code hold, which the program writes over by its own reckoning
        // (Daggerfall's texture-mapping spans: `mov dl, [eax+100000]` unrolled, the texture's address written in
        // at a stride, 0x25c300)
        let fixed_at: BTreeSet<u64> = self.dos_fixups.iter().map(|f| f.0).collect();
        let mut fields: BTreeMap<u32, Vec<u64>> = BTreeMap::new();
        for (&ip, _) in &seen {
            let Some((a, d, _)) = self.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) else { continue };
            let mut dec = iced_x86::Decoder::with_ip(32, &d[(ip - a) as usize..], ip, iced_x86::DecoderOptions::NONE);
            let i = dec.decode();
            let co = dec.get_constant_offsets(&i);
            let mut take = |off: usize, size: usize| if size == 4 {
                let at = ip + off as u64;
                if fixed_at.contains(&at) { return; }
                let o = (at - a) as usize;
                let v = u32::from_le_bytes(d[o..o + 4].try_into().unwrap());
                fields.entry(v).or_default().push(at);
            };
            if co.has_displacement() { take(co.displacement_offset(), co.displacement_size()); }
            if co.has_immediate() { take(co.immediate_offset(), co.immediate_size()); }
        }
        let (lo, hi) = (self.base, self.base + self.size);
        for (v, ats) in &fields {
            let v64 = u64::from(*v);
            if ats.len() < 32 || v64 < 0x10000 || (v64 >= lo && v64 < hi) || *v >= 0xFFFF_0000 { continue; }
            eprintln!("self-modifying code: placeholder 0x{v:x} in {} fields with no fixup", ats.len());
            self.patched.extend(ats.iter().copied());
        }
        // and a routine the program ends early by writing a return over one of its instructions (Daggerfall's unrolled
        // copy loops: `mov byte [ebx+routine], 0C3h`, a call, the byte put back): each instruction of the routine, up to
        // its own return, is checked for that return where it runs (main.rs; marked in `patched` with the top bit)
        let mut poked = 0;
        for (&ip, _) in &seen {
            let Some((a, d, _)) = self.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) else { continue };
            let i = iced_x86::Decoder::with_ip(32, &d[(ip - a) as usize..], ip, iced_x86::DecoderOptions::NONE).decode();
            if !(i.mnemonic() == iced_x86::Mnemonic::Mov && i.op_count() == 2 && i.op0_kind() == iced_x86::OpKind::Memory && i.memory_size().size() == 1
                && i.op1_kind() == iced_x86::OpKind::Immediate8 && i.immediate8() == 0xC3) { continue; }
            let mut at = i.memory_displacement32() as u64;
            while let Some(&e) = seen.get(&at) {
                let Some((a, d, _)) = self.sections.iter().find(|(a, d, _)| at >= *a && at < *a + d.len() as u64) else { break };
                if d[(at - a) as usize] == 0xC3 { break; }
                self.patched.insert(at | 1 << 63); poked += 1;
                at = e;
            }
        }
        if poked > 0 { eprintln!("self-modifying code: {poked} instructions a return can be written over"); }
        if let Ok(f) = std::env::var("PISCO_DOS_SPANS") {
            let _ = std::fs::write(format!("{f}.patched"), self.patched.iter().map(|a| format!("{a:x}\n")).collect::<String>());
        }
        if !self.patched.is_empty() { eprintln!("self-modifying code: {} fields written over ({} references to instructions' first bytes)", self.patched.len(), opcodes); }
        // PISCO_DOS_SPANS=<file> (a debugging aid): the instructions found, one "start end" a line, to tell code from data
        if let Ok(f) = std::env::var("PISCO_DOS_SPANS") {
            let _ = std::fs::write(f, seen.iter().map(|(s, e)| format!("{:x} {:x}\n", s, e)).collect::<String>());
        }
        if !spans.is_empty() { eprintln!("code in data objects: {} entries, {} bytes in {} spans", starts.len(), n, spans.len()); }
        self.text.extend(spans);
        self.seeds.extend(starts.iter().copied());
        self.seeds.sort();
        self.seeds.dedup();
    }
}

/// After ESP is loaded with SS (`lss esp`; `mov ss` or `pop ss` beside `mov esp`, in either order: a stack of a
/// selector's own, as Apogee's sound library's interrupt handler has in DOS memory): in lifted code ESP is a linear
/// address, SS's base in it (rt/dos/seg.c)
pub const SS_BASE: &str = "R[RSP]=dos_ss_esp(c,(u32)R[RSP]);";
/// Whether `i` loads SS, or ESP by a mov
fn loads_ss(i: &Instruction) -> bool { matches!(i.mnemonic(), iced_x86::Mnemonic::Mov | iced_x86::Mnemonic::Pop) && i.op0_kind() == iced_x86::OpKind::Register && i.op0_register() == Register::SS }
fn moves_esp(i: &Instruction) -> bool { i.mnemonic() == iced_x86::Mnemonic::Mov && i.op0_kind() == iced_x86::OpKind::Register && i.op0_register() == Register::ESP }
/// What follows `i` for the stack it loads: its base for the second of the two; an SS loaded alone is said (rt/dos/seg.c)
pub fn stack_load(prev: Option<&Instruction>, i: &Instruction, next: Option<&Instruction>) -> String {
    let prev = prev.filter(|p| p.next_ip() == i.ip());
    let next = next.filter(|n| i.next_ip() == n.ip());
    if moves_esp(i) && prev.is_some_and(loads_ss) || loads_ss(i) && prev.is_some_and(moves_esp) { SS_BASE.into() }
    else if loads_ss(i) && !next.is_some_and(moves_esp) { format!("dos_ss_alone(c,0x{:x}u);", i.ip()) }
    else { String::new() }
}

/// The constant bytes the program writes into its own code, by address (Image::stores_into_code)
pub static WRITTEN: std::sync::Mutex<BTreeMap<u64, BTreeSet<u8>>> = std::sync::Mutex::new(BTreeMap::new());

/// The written places that lie inside an instruction (Image::stores_into_code): addresses in fixups, but no entries
pub static FIELDS: std::sync::Mutex<BTreeSet<u64>> = std::sync::Mutex::new(BTreeSet::new());

/// Those that may be a routine's first byte all the same, their address loaded for something else than a store found:
/// candidates for entries, whose calls count once they are accepted (main.rs discover32)
pub static DOUBTED: std::sync::Mutex<BTreeSet<u64>> = std::sync::Mutex::new(BTreeSet::new());

/// The other instructions the program makes of the one at `ip` (its bytes `b`) by writing the bytes at `at`, which are
/// neither its displacement nor its immediate: Build's `settransreverse` turns `mov ah,[edi]` into `mov al,[edi]` by its
/// ModRM byte. Each is (the values of those bytes; the instruction). Only what the program writes as constants, and only
/// instructions of one kind and form that touch no flag (what follows may use the flags of the one that was linked):
/// where the bytes are anything else, main.rs stops the app.
#[allow(clippy::type_complexity)]
pub fn variants(i: &Instruction, b: &[u8], at: &[usize]) -> Vec<(Vec<(u64, u8)>, Instruction)> {
    use iced_x86::{Decoder, DecoderOptions, FlowControl};
    let ip = i.ip();
    let decode = |b: &[u8]| { let mut d = Decoder::with_ip(32, b, ip, DecoderOptions::NONE); let i = d.decode(); let c = d.get_constant_offsets(&i);
        (i, (c.displacement_offset(), c.displacement_size(), c.immediate_offset(), c.immediate_size())) };
    let flagless = |i: &Instruction| i.rflags_modified() == 0 && i.rflags_read() == 0;
    if at.is_empty() || !flagless(i) || i.flow_control() != FlowControl::Next { return Vec::new(); }
    let written = WRITTEN.lock().unwrap();
    let mut made: Vec<Vec<u8>> = vec![Vec::new()];
    for &k in at {
        let mut values = written.get(&(ip + k as u64)).cloned().unwrap_or_default();
        values.insert(b[k]);
        made = made.iter().flat_map(|m| values.iter().map(move |&v| { let mut m = m.clone(); m.push(v); m })).collect();
        if made.len() > 16 { return Vec::new(); }
    }
    let fields = decode(b).1;
    let mut out = Vec::new();
    for m in made {
        let mut bytes = b.to_vec();
        for (&k, &v) in at.iter().zip(&m) { bytes[k] = v; }
        if bytes == b { continue; }
        let (j, f) = decode(&bytes);
        if j.is_invalid() || j.len() != b.len() || f != fields || j.mnemonic() != i.mnemonic() || !flagless(&j) || j.flow_control() != FlowControl::Next { continue; }
        out.push((at.iter().zip(&m).map(|(&k, &v)| (ip + k as u64, v)).collect(), j));
    }
    out
}

/// Straight-line code from `ip` that reaches a return or a jump within 256 instructions, none of them invalid or one
/// only data decodes to.
fn decodes_to_return(bytes: &[u8], ip: u64) -> bool {
    use iced_x86::{Decoder, DecoderOptions, FlowControl};
    let mut dec = Decoder::with_ip(32, bytes, ip, DecoderOptions::NONE);
    for _ in 0..256 {
        if !dec.can_decode() { return false; }
        let i = dec.decode();
        if i.is_invalid() || odd(&i) { return false; }
        match i.flow_control() {
            FlowControl::Return | FlowControl::UnconditionalBranch | FlowControl::IndirectBranch => return true,
            _ => {}
        }
    }
    false
}

/// HMI's Sound Operating System drivers (`HMIDRV.386`, `HMIMDRV.386` beside the program): code the program reads
/// from the file at run time into memory of its own and far-calls through a selector whose base is that memory.
/// Each driver is lifted at a home address of its own after the image (its offsets from 0 are its addresses there),
/// its data read through DS (main.rs DOS_DS); rt/dos/blob.c finds which driver a selector's memory holds by its
/// first bytes, and runs the lifted one. (home, size, the driver's bytes)
pub static BLOBS: std::sync::Mutex<Vec<(u64, u64, Vec<u8>)>> = std::sync::Mutex::new(Vec::new());

/// The drivers of an HMI driver file: a name (32 bytes), 4 words (sizes, the device's id, flags), then the driver
pub fn hmi_drivers(d: &[u8]) -> Vec<(String, Vec<u8>)> {
    let mut out = Vec::new();
    let mut p = 0x2c;
    while p + 48 <= d.len() {
        let name: Vec<u8> = d[p..p + 32].iter().copied().take_while(|&b| b != 0).collect();
        if name.is_empty() || !name.iter().all(|b| b.is_ascii_graphic()) { break; }
        let size = u32::from_le_bytes(d[p + 36..p + 40].try_into().unwrap()) as usize;
        if size == 0 || p + 48 + size > d.len() { break; }
        out.push((String::from_utf8_lossy(&name).into_owned(), d[p + 48..p + 48 + size].to_vec()));
        p += 48 + size;
    }
    out
}

impl Image {
    /// Lifts the HMI drivers in `dir` with the program (BLOBS); the number of drivers
    pub fn add_hmi_drivers(&mut self, dir: &std::path::Path) -> usize {
        let Ok(list) = std::fs::read_dir(dir) else { return 0 };
        let mut files: Vec<std::path::PathBuf> = list.filter_map(|e| e.ok()).map(|e| e.path())
            .filter(|p| p.file_name().and_then(|n| n.to_str()).is_some_and(|n| { let n = n.to_ascii_uppercase(); n.starts_with("HMI") && n.ends_with(".386") && n != "HMIDET.386" })).collect();
        files.sort();
        let mut home = (self.base + self.size + 0xFFFF) & !0xFFFF;
        let mut blobs = BLOBS.lock().unwrap();
        let mut seen: BTreeSet<Vec<u8>> = BTreeSet::new();
        for f in files {
            let Ok(data) = std::fs::read(&f) else { continue };
            for (_, code) in hmi_drivers(&data) {
                if code.len() < 0x40 || !seen.insert(code.clone()) { continue; }
                let size = code.len() as u64;
                // where it starts (its first instruction: `jmp` to the dispatcher), and the offsets of its functions:
                // the table between its header and that code (and any word of it that is code up to a return)
                let mut seeds = vec![home];
                let jmp_to = if code[0] == 0xE9 { (5 + i32::from_le_bytes(code[1..5].try_into().unwrap()) as i64) as u64 } else { 0 };
                for o in 0x40..(jmp_to.min(size) as usize).saturating_sub(3) {
                    let v = u32::from_le_bytes(code[o..o + 4].try_into().unwrap()) as u64;
                    if v >= 0x40 && v < size && v >= jmp_to.min(size) / 2 && decodes_to_return(&code[v as usize..], home + v) { seeds.push(home + v); }
                }
                self.sections.push((home, code.clone(), size));
                self.text.push((home, home + size));
                blobs.push((home, size, code.clone()));
                let flood = self.flood(&seeds);
                // and handlers it installs (`mov edx, offset handler` for DPMI 0205h): an immediate that is code
                let mut more = Vec::new();
                for (&ip, _) in &flood {
                    let i = iced_x86::Decoder::with_ip(32, &code[(ip - home) as usize..], ip, iced_x86::DecoderOptions::NONE).decode();
                    for k in 0..i.op_count() {
                        if matches!(i.op_kind(k), iced_x86::OpKind::Immediate32 | iced_x86::OpKind::Immediate8to32) {
                            let v = i.immediate(k);
                            if v >= 0x40 && v < size && !flood.contains_key(&(home + v)) && decodes_to_return(&code[v as usize..], home + v) && !flood.range(..home + v).next_back().is_some_and(|(_, &e)| e > home + v) { more.push(home + v); }
                        }
                    }
                }
                // its own selector, which its initialization writes over a `mov r16, 0FFFFh` before a segment load:
                // a patched field (main.rs), read where the program loaded it (rt/dos/blob.c sets dos_blob_delta)
                for (&ip, _) in &flood {
                    let mut dec = iced_x86::Decoder::with_ip(32, &code[(ip - home) as usize..], ip, iced_x86::DecoderOptions::NONE);
                    let i = dec.decode();
                    if i.mnemonic() == iced_x86::Mnemonic::Mov && i.op_count() == 2 && i.op1_kind() == iced_x86::OpKind::Immediate16 && i.immediate16() == 0xFFFF {
                        let co = dec.get_constant_offsets(&i);
                        self.patched.insert(ip + co.immediate_offset() as u64);
                    }
                }
                seeds.extend(more);
                self.seeds.extend(seeds.iter().copied());
                home = (home + size + 0xFFF) & !0xFFF;
            }
        }
        self.seeds.sort(); self.seeds.dedup();
        let n = blobs.len();
        if n > 0 {
            self.size = home - self.base;
            self.ranges = vec![(self.base, self.base + self.size)];
            eprintln!("HMI drivers: {n} lifted with the program, at 0x{:x}..0x{home:x}", blobs[0].0);
        }
        n
    }
}

/// The instructions of a protected-mode program under a DOS extender, each a call of the
/// runtime (rt/dos/): software interrupts, I/O ports, segment registers and far calls. None: the emitters shared
/// with other 32-bit apps lift it.
pub(super) fn insn(i: &Instruction) -> Option<String> {
    use Mnemonic as M;
    let next = i.next_ip();
    let reg = |n: u32| i.op_kind(n) == OpKind::Register;
    let sreg = |n: u32| reg(n) && i.op_register(n).is_segment_register();
    let seg_index = |r: Register| match r { Register::ES => 0, Register::CS => 1, Register::SS => 2, Register::DS => 3, Register::FS => 4, _ => 5 };
    let port = || if (reg(0) && i.op0_register() == Register::DX && i.mnemonic() == M::Out) || (i.mnemonic() == M::In && reg(1) && i.op_register(1) == Register::DX) { "(u16)R[RDX]".to_string() }
        else { format!("0x{:x}", if i.mnemonic() == M::In { i.immediate(1) } else { i.immediate(0) }) };
    let slot = i.stack_pointer_increment().unsigned_abs();
    Some(match i.mnemonic() {
        M::Int => format!("rt_int(c,0x{:x},&f);", i.immediate(0) & 0xFF),
        M::Int3 => format!("rt_int(c,3,&f);"),
        M::In => wr(i, 0, &format!("rt_in(c,{},{})", port(), i.op_register(0).size())),
        M::Out => format!("rt_out(c,{},{},{});", port(), i.op_register(1).size(), rreg(i.op_register(1))),
        M::Cli => "rt_cli(c);".into(),
        M::Sti => "rt_sti(c);".into(),
        M::Hlt => "rt_hlt(c);".into(),
        M::Mov if sreg(0) => format!("rt_wseg(c,{},(u16){});", seg_index(i.op0_register()), rd(i, 1)),
        M::Mov if sreg(1) => wr(i, 0, &format!("rt_rseg(c,{})", seg_index(i.op_register(1)))),
        M::Push if sreg(0) => format!("PUSH{b}(rt_rseg(c,{}));", seg_index(i.op_register(0)), b = slot * 8),
        M::Pop if sreg(0) => format!("{{u32 t=POP{b}();rt_wseg(c,{},(u16)t);}}", seg_index(i.op_register(0)), b = slot * 8),
        // a far pointer (offset, then selector) into a register and a segment register
        M::Les | M::Lds | M::Lfs | M::Lgs | M::Lss => {
            let s = match i.mnemonic() { M::Les => 0, M::Lss => 2, M::Lds => 3, M::Lfs => 4, _ => 5 };
            let w = i.op0_register().size();
            format!("{{u32 a_={};u16 s_=M16(a_+{w});{}rt_wseg(c,{s},s_);{}}}", ea(i), wr(i, 0, &format!("M{}(a_)", w * 8)), if i.mnemonic() == M::Lss { SS_BASE } else { "" })
        }
        // far calls and returns: the selector is pushed and popped beside the offset; the code is all one segment
        M::Call if i.is_call_far_indirect() => format!("{{u32 a_={};u32 t=M32(a_);u16 s_=M16(a_+4);PUSH32(rt_rseg(c,1));PUSH32(0x{next:x}u);dos_call_far(c,s_,t);}}", ea(i)),
        M::Call if i.is_call_far() => format!("PUSH32(rt_rseg(c,1));PUSH32(0x{next:x}u);dos_call_far(c,0x{:x},0x{:x}u);", i.far_branch_selector(), i.far_branch32()),
        M::Jmp if i.is_jmp_far_indirect() => format!("{{u32 t=M32({});rt_call(c,t);return;}}", ea(i)),
        // (a far return to a default interrupt handler: chaining to the vector it replaced, `push cs:eip; retf`)
        M::Retf => format!("{{u32 t_=M32(R[RSP]);R[RSP]=(u32)(R[RSP]+{});c->eflags=eflags_get(c,&f);if(dos_is_stub(t_))dos_stub(c,t_);return;}}", 8 + if i.op_count() == 1 { i.immediate(0) } else { 0 }),
        // an interrupt handler's return: EIP, CS and EFLAGS (the runtime pushed them: rt/dos/irq.c)
        // (the end of an interrupt's handler, however deep in its calls: rt/dos/irq.c dos_iret)
        M::Iretd => "{u32 t=M32(R[RSP]+8);R[RSP]=(u32)(R[RSP]+12);eflags_set(c,&f,t);dos_iret(c);return;}".into(),
        // the descriptor checks of a flat program: every selector is readable, its limit 4 GiB
        M::Verr | M::Verw => "f.zf=1;".into(),
        M::Lsl | M::Lar => format!("{}f.zf=1;", wr(i, 0, if i.mnemonic() == M::Lsl { "0xFFFFFFFFu" } else { "0x00CFF300u" })),
        M::Smsw => wr(i, 0, "0x1u"),
        // CR0 (an FPU check toggles its bits): protected mode and a coprocessor, and writes change nothing
        M::Mov if reg(1) && i.op_register(1).is_cr() => wr(i, 0, "0x11u"),
        M::Mov if reg(0) && i.op0_register().is_cr() => String::new(),
        M::Sidt | M::Sgdt => format!("{{u32 a_={};M16(a_)=0x7FF;M32(a_+2)=0;}}", ea(i)),
        // port strings (the VGA's palette: `rep outsb` to 3C9h): DS:ESI to the port DX, the port to ES:EDI
        M::Outsb | M::Outsw | M::Outsd | M::Insb | M::Insw | M::Insd => {
            let n = match i.mnemonic() { M::Outsb | M::Insb => 1, M::Outsw | M::Insw => 2, _ => 4 };
            let src = match i.segment_prefix() { Register::ES => "c->sb[0]", Register::FS => "c->fs_base", Register::GS => "c->gs_base", Register::CS | Register::SS => "0", _ => "c->sb[3]" };
            let one = if matches!(i.mnemonic(), M::Outsb | M::Outsw | M::Outsd) {
                format!("rt_out(c,(u16)R[RDX],{n},M{u}((u32)(R[RSI]+{src})));R[RSI]=(u32)(R[RSI]+d);", u = n * 8)
            } else {
                format!("M{u}((u32)(R[RDI]+c->sb[0]))=(u{u})rt_in(c,(u16)R[RDX],{n});R[RDI]=(u32)(R[RDI]+d);", u = n * 8)
            };
            if i.has_rep_prefix() { format!("{{s32 d=f.df?-{n}:{n};while((u32)R[RCX]){{{one}R[RCX]=(u32)(R[RCX]-1);}}}}") } else { format!("{{s32 d=f.df?-{n}:{n};{one}}}") }
        }
        // string instructions: the destination is ES:EDI, the source DS:ESI (or the override's segment)
        _ if i.is_string_instruction() && !matches!(i.mnemonic(), M::Insb | M::Insw | M::Insd | M::Outsb | M::Outsw | M::Outsd) => {
            use M::*;
            let (kind, n) = match i.mnemonic() {
                Movsb => ("movs", 1), Movsw => ("movs", 2), Movsd => ("movs", 4), Stosb => ("stos", 1), Stosw => ("stos", 2), Stosd => ("stos", 4),
                Lodsb => ("lods", 1), Lodsw => ("lods", 2), Lodsd => ("lods", 4), Cmpsb => ("cmps", 1), Cmpsw => ("cmps", 2), Cmpsd => ("cmps", 4),
                Scasb => ("scas", 1), Scasw => ("scas", 2), Scasd => ("scas", 4), _ => return None,
            };
            if (0..i.op_count()).any(|k| matches!(i.op_kind(k), OpKind::MemorySegSI | OpKind::MemoryESDI)) { return None; }
            let src = match i.segment_prefix() { Register::ES => "c->sb[0]", Register::FS => "c->fs_base", Register::GS => "c->gs_base", Register::CS | Register::SS => "0", _ => "c->sb[3]" };
            let u = n * 8;
            let (di, si) = ("R[RDI]=(u32)(R[RDI]+d);", "R[RSI]=(u32)(R[RSI]+d);");
            let (dst_a, src_a) = ("(u32)(R[RDI]+c->sb[0])".to_string(), format!("(u32)(R[RSI]+{src})"));
            let one = match kind {
                "stos" => format!("M{u}({dst_a})=(u{u})R[0];{di}"),
                "movs" => format!("M{u}({dst_a})=M{u}({src_a});{di}{si}"),
                "lods" => format!("{}{si}", wreg(reg_of(n), &format!("M{u}({src_a})"))),
                "cmps" => format!("(void)sub{u}(&f,M{u}({src_a}),M{u}({dst_a}),0);{di}{si}"),
                _ => format!("(void)sub{u}(&f,(u{u})R[0],M{u}({dst_a}),0);{di}"),
            };
            let dir = format!("s32 d=f.df?-{n}:{n};");
            let dec = "R[RCX]=(u32)(R[RCX]-1);";
            let rep = i.has_rep_prefix() || i.has_repne_prefix();
            match kind {
                "movs" if rep => format!("dos_rep_movs(c,f.df,{n},{src});"),
                "stos" if rep => format!("dos_rep_stos(c,f.df,{n});"),
                "lods" if rep => format!("{{{dir}while((u32)R[RCX]){{{one}{dec}}}}}"),
                _ if i.has_repe_prefix() => format!("{{{dir}while((u32)R[RCX]){{{one}{dec}if(!f.zf)break;}}}}"),
                _ if i.has_repne_prefix() => format!("{{{dir}while((u32)R[RCX]){{{one}{dec}if(f.zf)break;}}}}"),
                _ => format!("{{{dir}{one}}}"),
            }
        }
        _ => return None,
    })
}
