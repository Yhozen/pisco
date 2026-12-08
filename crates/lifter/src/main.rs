// SPDX-License-Identifier: GPL-2.0-or-later
//! Static recompiler: an x86-64 (PE32+) or 32-bit x86 (PE32) image, or a statically linked x86-64 ELF -> C (one
//! function per guest function),
//! to be compiled to WebAssembly. Also the census: what an image uses that the lifter does not handle yet.

use iced_x86::{CodeSize, ConditionCode, Decoder, DecoderOptions, FlowControl, Formatter, Instruction, InstructionInfoFactory, IntelFormatter, Mnemonic, OpAccess, OpKind, Register};
use object::read::pe::{ImageNtHeaders, PeFile, PeFile32, PeFile64};
use object::{LittleEndian as LE, Object, ObjectSection};
use std::collections::{BTreeMap, BTreeSet};
use std::fmt::Write as _;

mod atari2600;
mod rv64;
mod a64;
mod backend;
use backend::{has_loop, has_sparse_loop, local_regs, lr_call_bytes, local_regs_fn, machine_stores, part_bytes, split_body, PIECE};
mod avx;
mod dos;
mod libcfp;
mod ps5;

/// Guest addresses handed out for imports (the IAT slots hold these).
const IMPORT_BASE: u64 = 0x0F80_0000;

#[derive(Clone)]
struct Image {
    bits: u32, // 64 (PE32+) or 32 (PE32): the width of a pointer, a stack slot, an import slot, a relocation
    base: u64,
    entry: u64,
    sections: Vec<(u64, Vec<u8>, u64)>, // va, file bytes, virtual size
    raw: Vec<u64>,                      // each section's offset in the file
    dirs: Vec<(u64, u64)>,              // data directories (rva, size)
    stack_reserve: u64,
    fixed: bool, // IMAGE_FILE_RELOCS_STRIPPED
    orig_base: u64,
    text: Vec<(u64, u64)>,              // executable ranges
    pdata: BTreeMap<u64, u64>,          // function begin -> end
    unwind: BTreeMap<u64, u64>,         // function begin -> its UNWIND_INFO
    imports: Vec<(u64, String)>,        // IAT slot va, "dll!name"
    relocs: Vec<u64>,                   // addresses of absolute pointers (`bits` wide)
    size: u64,                          // SizeOfImage
    is_dll: bool,
    exports: Vec<(String, u32, u64)>,   // name ("" if by ordinal only), ordinal, VA (forwarders left out)
    /// in a merged view of several images: each image's (base, end)
    ranges: Vec<(u64, u64)>,
    /// an ELF (a Linux app): it has no imports and no exception table
    elf: bool,
    /// an ELF: the function starts its symbols and its unwind tables (.eh_frame) name
    seeds: Vec<u64>,
    /// a machine's image: the symbols its runtime and the lifter look for (common_startup_64, early_top_pgt,
    /// __switch_to_asm), as (address, size)
    named: BTreeMap<String, (u64, u64)>,
    /// a machine's image: immediates the kernel patches at boot (Linux's runtime constants: the sections
    /// runtime_ptr_* and runtime_shift_*), by the address of the immediate; they are read from memory
    patched: BTreeSet<u64>,
    /// an ELF: the C library's setjmp (1), sigsetjmp (2) and longjmp (3), by their symbols
    jumps: BTreeMap<u64, u8>,
    /// a PS5 app (ps5.rs): imports from the system's libraries by NID, relocations whose values the image keeps
    ps5: bool,
    /// --machine: the image of a machine's own software (an operating system's kernel, rt/microvm-x64): it stays at
    /// its link addresses, which are not addresses of the module's memory (the machine has page tables)
    machine: bool,
    /// a PS5 app: the value each relocation (`relocs`, in the same order) makes, at the image's base
    reloc_values: Vec<u64>,
    /// a DOS app (dos.rs): an LE program a DOS extender ran; its fixups (address, value, width) and its first stack
    dos: bool,
    dos_fixups: Vec<(u64, u64, u8)>,
    dos_stack: u64,
}

impl Image {
    fn load(data: &[u8], machine: bool) -> Result<Image, String> {
        if ps5::is_ps5(data) {
            return Image::from_ps5_elf(data);
        }
        if dos::is_le(data) {
            return Image::from_le(data);
        }
        if data.starts_with(b"\x7fELF") {
            return Image::from_elf(data, machine);
        }
        match PeFile64::parse(data) {
            Ok(pe) => Image::from_pe(&pe, 64),
            Err(e) => match PeFile32::parse(data) {
                Ok(pe) => Image::from_pe(&pe, 32),
                Err(_) => Err(e.to_string()),
            },
        }
    }
    fn from_pe<Pe: ImageNtHeaders>(pe: &PeFile<Pe>, bits: u32) -> Result<Image, String> {
        let base = pe.relative_address_base();
        let opt = pe.nt_headers().optional_header();
        let entry = base + u64::from(object::read::pe::ImageOptionalHeader::address_of_entry_point(opt));
        let mut sections = Vec::new();
        let mut raw = Vec::new();
        let mut text = Vec::new();
        for s in pe.sections() {
            let hdr = s.pe_section();
            let va = s.address();
            let vsize = u64::from(hdr.virtual_size.get(LE));
            sections.push((va, s.data().map_err(|e| e.to_string())?.to_vec(), vsize));
            raw.push(u64::from(hdr.pointer_to_raw_data.get(LE)));
            if hdr.characteristics.get(LE) & 0x2000_0000 != 0 {
                text.push((va, va + vsize));
            }
        }
        let dirs: Vec<(u64, u64)> = (0..16).map(|n| pe.data_directory(n).map(|d| (u64::from(d.virtual_address.get(LE)), u64::from(d.size.get(LE)))).unwrap_or((0, 0))).collect();
        let stack_reserve = object::read::pe::ImageOptionalHeader::size_of_stack_reserve(opt);
        let mut relocs = Vec::new();
        if let Some(dir) = pe.data_directory(5) {
            let (rva, size) = (u64::from(dir.virtual_address.get(LE)), u64::from(dir.size.get(LE)));
            let find = |va: u64| sections.iter().find(|(a, d, _)| va >= *a && va < *a + d.len() as u64).map(|(a, d, _)| d[(va - a) as usize..].to_vec());
            let blob = find(base + rva).unwrap_or_default();
            let mut at = 0usize;
            while at + 8 <= (size as usize).min(blob.len()) {
                let page = u32::from_le_bytes(blob[at..at + 4].try_into().unwrap()) as u64;
                let len = u32::from_le_bytes(blob[at + 4..at + 8].try_into().unwrap()) as usize;
                if len < 8 { break; }
                for k in (at + 8..at + len).step_by(2) {
                    let e = u16::from_le_bytes([blob[k], blob[k + 1]]);
                    match (e >> 12, bits) {
                        (0, _) => {}
                        (10, 64) | (3, 32) => relocs.push(base + page + u64::from(e & 0xFFF)), // DIR64; HIGHLOW
                        (t, _) => return Err(format!("relocation type {t} not supported")),
                    }
                }
                at += len;
            }
        }
        let size = u64::from(object::read::pe::ImageOptionalHeader::size_of_image(opt));
        let characteristics = pe.nt_headers().file_header().characteristics.get(LE);
        let mut img = Image { bits, base, entry, sections, text, pdata: BTreeMap::new(), unwind: BTreeMap::new(), imports: Vec::new(), relocs, raw, orig_base: base, dirs, stack_reserve,
            fixed: characteristics & 1 != 0, size, is_dll: characteristics & 0x2000 != 0, exports: Vec::new(), ranges: vec![(base, base + size)], elf: false, seeds: Vec::new(), jumps: BTreeMap::new(), ps5: false, machine: false, named: BTreeMap::new(), patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false, dos_fixups: Vec::new(), dos_stack: 0 };
        if let Some(Some(table)) = pe.export_table().ok() {
            if let Ok(list) = table.exports() {
                for e in list {
                    if let object::read::pe::ExportTarget::Address(rva) = e.target {
                        let name = e.name.map(|n| String::from_utf8_lossy(n).into_owned()).unwrap_or_default();
                        img.exports.push((name, e.ordinal, base + u64::from(rva)));
                    }
                }
            }
        }
        // exception table: 12-byte RUNTIME_FUNCTION entries (x64 only: 32-bit x86 has none)
        if let Some(dir) = pe.data_directory(3).filter(|_| bits == 64) {
            let (rva, size) = (u64::from(dir.virtual_address.get(LE)), u64::from(dir.size.get(LE)));
            for i in 0..size / 12 {
                let at = base + rva + i * 12;
                if let (Some(b), Some(e), Some(u)) = (img.u32(at), img.u32(at + 4), img.u32(at + 8)) {
                    if b != 0 {
                        img.pdata.insert(base + u64::from(b), base + u64::from(e));
                        img.unwind.insert(base + u64::from(b), base + u64::from(u & !1));
                    }
                }
            }
        }
        if let Some(table) = pe.import_table().map_err(|e| e.to_string())? {
            let mut descs = table.descriptors().map_err(|e| e.to_string())?;
            while let Some(d) = descs.next().map_err(|e| e.to_string())? {
                let dll = String::from_utf8_lossy(table.name(d.name.get(LE)).map_err(|e| e.to_string())?).to_lowercase();
                let first = if d.original_first_thunk.get(LE) != 0 { d.original_first_thunk.get(LE) } else { d.first_thunk.get(LE) };
                let mut thunks = table.thunks(first).map_err(|e| e.to_string())?;
                let mut slot = base + u64::from(d.first_thunk.get(LE));
                while let Some(t) = thunks.next::<Pe>().map_err(|e| e.to_string())? {
                    let name = match table.import::<Pe>(t).map_err(|e| e.to_string())? {
                        object::read::pe::Import::Name(_, n) => String::from_utf8_lossy(n).into_owned(),
                        object::read::pe::Import::Ordinal(o) => format!("#{o}"),
                    };
                    img.imports.push((slot, format!("{dll}!{name}")));
                    slot += u64::from(bits / 8);
                }
            }
        }
        Ok(img)
    }
    /// A Linux app: a statically linked x86-64 ELF that is not position-independent. Its loadable segments are the
    /// "sections"; the functions are found from its symbols and its unwind tables, then as in a PE (call targets,
    /// code addresses in data).
    fn from_elf(data: &[u8], machine: bool) -> Result<Image, String> {
        use object::elf;
        use object::read::elf::{ElfFile64, FileHeader, ProgramHeader};
        use object::{ObjectSymbol, SymbolKind};
        let file = ElfFile64::<object::Endianness>::parse(data).map_err(|e| e.to_string())?;
        let (h, en) = (file.elf_header(), file.endian());
        if h.e_machine(en) != elf::EM_X86_64 { return Err("an ELF for another machine than x86-64".into()); }
        let phdrs = h.program_headers(en, data).map_err(|e| e.to_string())?;
        if phdrs.iter().any(|p| matches!(p.p_type(en), elf::PT_INTERP | elf::PT_DYNAMIC)) || h.e_type(en) != elf::ET_EXEC {
            return Err("a dynamically linked or position-independent ELF: a Linux app is linked with -static -no-pie".into());
        }
        let (mut sections, mut raw, mut text) = (Vec::new(), Vec::new(), Vec::new());
        for p in phdrs.iter().filter(|p| p.p_type(en) == elf::PT_LOAD) {
            let (va, off, filesz, memsz) = (p.p_vaddr(en), p.p_offset(en), p.p_filesz(en), p.p_memsz(en));
            let bytes = data.get(off as usize..(off + filesz) as usize).ok_or("a segment reaches past the end of the file")?;
            sections.push((va, bytes.to_vec(), memsz));
            raw.push(off);
            if p.p_flags(en) & elf::PF_X != 0 { text.push((va, va + memsz)); }
            if p.p_flags(en) & elf::PF_W == 0 { ro_ranges(|r| r.push((va, va + filesz))); }
        }
        // an image in the upper half of the address space is a machine's own (a kernel), said so or not
        let machine = machine || sections.iter().any(|s| s.0 >> 47 != 0);
        if machine {
            // a kernel's executable segment holds its read-only data too: its code is what its sections say is code
            use object::{Object, ObjectSection, SectionFlags};
            text = file.sections().filter(|s| matches!(s.flags(), SectionFlags::Elf { sh_flags } if sh_flags & u64::from(elf::SHF_EXECINSTR) != 0)).map(|s| (s.address(), s.address() + s.size())).collect();
        }
        let base = sections.iter().map(|s| s.0).min().ok_or("no loadable segment")? & !0xFFF;
        let size = ((sections.iter().map(|s| s.0 + s.2).max().unwrap() + 0xFFF) & !0xFFF) - base;
        let mut img = Image { bits: 64, base, entry: h.e_entry(en), sections, text, pdata: BTreeMap::new(), unwind: BTreeMap::new(), imports: Vec::new(), relocs: Vec::new(), raw, orig_base: base,
            dirs: Vec::new(), stack_reserve: 8 << 20, fixed: true, size, is_dll: false, exports: Vec::new(), ranges: vec![(base, base + size)], elf: true, seeds: Vec::new(), jumps: BTreeMap::new(), ps5: false, machine, named: BTreeMap::new(), patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false, dos_fixups: Vec::new(), dos_stack: 0 };
        // symbols: functions, and the labels of hand-written assembly (no type)
        for sym in file.symbols() {
            let a = sym.address();
            if machine && (matches!(sym.name().unwrap_or(""), "common_startup_64" | "early_top_pgt" | "__switch_to_asm" | "do_task_dead" | "early_idt_handler_array" | "irq_entries_start" | "spurious_entries_start")
                || sym.name().unwrap_or("").starts_with("__SCT__")) {
                img.named.insert(sym.name().unwrap_or("").to_string(), (a, sym.size()));
            }
            if !img.is_code(a) || !matches!(sym.kind(), SymbolKind::Text | SymbolKind::Unknown | SymbolKind::Label) { continue; }
            img.seeds.push(a);
            // (LIFTER_HLE=1: the C library's memcpy, memmove, memset and strlen, by their symbols, run as the host's)
            if !machine && matches!(sym.name().unwrap_or(""), "memcpy" | "memmove" | "memset" | "strlen") && hle_on() {
                img.named.insert(format!("hle:{}", sym.name().unwrap_or("")), (a, sym.size()));
            }
            match sym.name().unwrap_or("") {
                "setjmp" | "_setjmp" | "__setjmp" | "___setjmp" => { img.jumps.insert(a, 1); }
                "sigsetjmp" | "__sigsetjmp" => { img.jumps.insert(a, 2); }
                "longjmp" | "_longjmp" | "__longjmp" => { img.jumps.insert(a, 3); }
                _ => {}
            }
        }
        // stripped (no setjmp, longjmp symbol): musl's x86-64 setjmp and longjmp by their bytes (src/setjmp/x86_64/*.s;
        // a longjmp resumes after the call of a setjmp, which the lifter knows only of one it knows)
        if !img.jumps.values().any(|&k| k == 1) || !img.jumps.values().any(|&k| k == 3) {
            const SETJMP: &[u8] = &[0x48, 0x89, 0x1f, 0x48, 0x89, 0x6f, 0x08, 0x4c, 0x89, 0x67, 0x10, 0x4c, 0x89, 0x6f, 0x18, 0x4c, 0x89, 0x77, 0x20,
                0x4c, 0x89, 0x7f, 0x28, 0x48, 0x8d, 0x54, 0x24, 0x08, 0x48, 0x89, 0x57, 0x30, 0x48, 0x8b, 0x14, 0x24, 0x48, 0x89, 0x57, 0x38, 0x31, 0xc0, 0xc3];
            const LONGJMP: &[u8] = &[0x31, 0xc0, 0x83, 0xfe, 0x01, 0x11, 0xf0, 0x48, 0x8b, 0x1f, 0x48, 0x8b, 0x6f, 0x08, 0x4c, 0x8b, 0x67, 0x10, 0x4c, 0x8b,
                0x6f, 0x18, 0x4c, 0x8b, 0x77, 0x20, 0x4c, 0x8b, 0x7f, 0x28, 0x48, 0x8b, 0x67, 0x30, 0xff, 0x67, 0x38];
            let mut found: Vec<(u64, u8)> = Vec::new();
            for (va, bytes, _) in &img.sections {
                for (pat, kind) in [(SETJMP, 1u8), (LONGJMP, 3u8)] {
                    if img.jumps.values().any(|&k| k == kind) { continue; }
                    for k in 0..bytes.len().saturating_sub(pat.len() - 1) {
                        if &bytes[k..k + pat.len()] == pat && img.is_code(va + k as u64) { found.push((va + k as u64, kind)); }
                    }
                }
            }
            for (a, kind) in found { img.jumps.insert(a, kind); img.seeds.push(a); }
        }
        // .eh_frame: each FDE begins a function (what is left of the functions when the symbols are stripped)
        let mut fdes: BTreeMap<u64, u64> = BTreeMap::new(); // an FDE's function: start -> length
        if let Some(sec) = file.section_by_name(".eh_frame") {
            let (va, d) = (sec.address(), sec.data().map_err(|e| e.to_string())?);
            let mut cies: BTreeMap<usize, u8> = BTreeMap::new(); // a CIE's offset -> how its FDEs encode addresses
            let mut at = 0usize;
            while at + 8 <= d.len() {
                let len = u32::from_le_bytes(d[at..at + 4].try_into().unwrap()) as usize;
                if len == 0 || len == 0xFFFF_FFFF || at + 4 + len > d.len() { break; }
                let id = u32::from_le_bytes(d[at + 4..at + 8].try_into().unwrap()) as usize;
                let mut p = at + 8;
                if id == 0 {
                    let mut enc = 0u8; // absolute 8-byte addresses unless the augmentation says otherwise
                    let version = d[p];
                    p += 1;
                    let aug: Vec<u8> = d[p..].iter().copied().take_while(|&b| b != 0).collect();
                    p += aug.len() + 1;
                    let ok = (|| {
                        uleb(d, &mut p)?; uleb(d, &mut p)?; // the alignment factors
                        if version == 1 { p += 1 } else { uleb(d, &mut p)?; }
                        if aug.first() == Some(&b'z') {
                            uleb(d, &mut p)?;
                            for c in &aug[1..] {
                                match c {
                                    b'R' => { enc = *d.get(p)?; p += 1; }
                                    b'L' => p += 1,
                                    b'P' => { let e = *d.get(p)?; p += 1; encoded(d, &mut p, e)?; }
                                    _ => {}
                                }
                            }
                        }
                        Some(())
                    })();
                    if ok.is_some() { cies.insert(at, enc); }
                } else if let Some(&enc) = (at + 4).checked_sub(id).and_then(|c| cies.get(&c)) {
                    let field = va + p as u64;
                    if let Some(v) = encoded(d, &mut p, enc) {
                        let a = if enc & 0x70 == 0x10 { field.wrapping_add(v) } else { v };
                        if img.is_code(a) { img.seeds.push(a); }
                        if let Some(l) = encoded(d, &mut p, enc & 0x0F) { fdes.insert(a, l); }
                    }
                }
                at += 4 + len;
            }
        }
        if machine {
            // Linux's runtime constants: each entry the address of an immediate, relative to the entry
            use object::{Object, ObjectSection};
            for sec in file.sections().filter(|s| s.name().is_ok_and(|n| n.starts_with("runtime_ptr_") || n.starts_with("runtime_shift_"))) {
                let (va, d) = (sec.address(), sec.data().map_err(|e| e.to_string())?);
                for (k, e) in d.chunks_exact(4).enumerate() {
                    img.patched.insert((va + 4 * k as u64).wrapping_add(i32::from_le_bytes(e.try_into().unwrap()) as i64 as u64));
                }
            }
            // a kernel's exception table (Linux's __ex_table: {insn, fixup, data}, each relative to its own field): the
            // fix-up addresses are entered by address when a fault is fixed up, so each is a function's start
            if let Some(sec) = file.section_by_name("__ex_table") {
                let (va, d) = (sec.address(), sec.data().map_err(|e| e.to_string())?);
                for (k, e) in d.chunks_exact(12).enumerate() {
                    let fixup = (va + 12 * k as u64 + 4).wrapping_add(i32::from_le_bytes(e[4..8].try_into().unwrap()) as i64 as u64);
                    if img.is_code(fixup) { img.seeds.push(fixup); }
                }
            }
        }
        // (LIFTER_HLE=1: the C library's hot helpers known by their bytes, with or without symbols: libcfp.rs)
        if !machine && hle_on() {
            let secs: Vec<(u64, &[u8])> = img.sections.iter().map(|(va, b, _)| (*va, b.as_slice())).collect();
            let found = libcfp::find(&secs, &|a| img.is_code(a), &img.seeds, &fdes, &|n| hle_op(n, "zig-").is_some() || hle_op(n, "musl-").is_some());
            let mut add = Vec::new();
            for f in found {
                let Some(op) = hle_op(f.name, f.origin) else { continue };
                if std::env::var_os("LIFTER_HLE_LOG").is_some() { eprintln!("hle: {} ({}) at 0x{:x}, {} B", f.name, f.origin, f.va, f.len); }
                add.push((format!("hle:{op}@{:x}", f.va), f.va, f.len));
            }
            for (k, a, l) in add {
                if img.named.iter().any(|(n, v)| n.starts_with("hle:") && v.0 == a) { continue; }
                img.named.insert(k, (a, l));
                img.seeds.push(a);
            }
        }
        img.seeds.sort();
        img.seeds.dedup();
        // a label of hand-written assembly has no size: it reaches to the next function
        let seeds = img.seeds.clone();
        for (a, n) in img.named.values_mut() {
            if *n == 0 { *n = seeds.iter().find(|&&s| s > *a).map(|s| s - *a).unwrap_or(4096); }
        }
        // Linux's arrays of interrupt entry stubs: the IDT points at each stub, which no symbol names
        for (name, stride) in [("early_idt_handler_array", 9u64), ("irq_entries_start", 8), ("spurious_entries_start", 8)] {
            if let Some(&(a, n)) = img.named.get(name) { for k in 0..n / stride { img.seeds.push(a + k * stride); } }
        }
        img.seeds.sort();
        img.seeds.dedup();
        Ok(img)
    }
    /// Moves the image to `to`: every address it holds and every address we keep.
    fn rebase(&mut self, to: u64) -> Result<(), String> {
        let d = to.wrapping_sub(self.base);
        if d == 0 { return Ok(()); }
        if self.fixed { return Err("the image was linked without relocations (/FIXED) and cannot be moved".into()); }
        let w = (self.bits / 8) as usize; // a relocation patches a pointer of the image's width
        for &r in &self.relocs.clone() {
            let (sa, data, _) = self.sections.iter_mut().find(|(a, d, _)| r >= *a && r + w as u64 <= *a + d.len() as u64).ok_or(format!("relocation at 0x{r:x} outside the file data"))?;
            let o = (r - *sa) as usize;
            let mut b = [0u8; 8];
            b[..w].copy_from_slice(&data[o..o + w]);
            let v = u64::from_le_bytes(b).wrapping_add(d);
            data[o..o + w].copy_from_slice(&v.to_le_bytes()[..w]);
        }
        let mv = |a: &mut u64| *a = a.wrapping_add(d);
        mv(&mut self.base); mv(&mut self.entry);
        self.sections.iter_mut().for_each(|s| mv(&mut s.0));
        self.text.iter_mut().for_each(|t| { mv(&mut t.0); mv(&mut t.1) });
        self.pdata = self.pdata.iter().map(|(b, e)| (b.wrapping_add(d), e.wrapping_add(d))).collect();
        self.unwind = self.unwind.iter().map(|(b, u)| (b.wrapping_add(d), u.wrapping_add(d))).collect();
        self.imports.iter_mut().for_each(|i| mv(&mut i.0));
        self.relocs.iter_mut().for_each(mv);
        self.reloc_values.iter_mut().for_each(mv);
        self.seeds.iter_mut().for_each(mv);
        self.jumps = self.jumps.iter().map(|(a, k)| (a.wrapping_add(d), *k)).collect();
        self.exports.iter_mut().for_each(|e| mv(&mut e.2));
        self.ranges.iter_mut().for_each(|r| { mv(&mut r.0); mv(&mut r.1) });
        Ok(())
    }
    /// The base of the image `va` is in (RVAs in an image's tables are relative to it).
    fn base_of(&self, va: u64) -> u64 {
        self.ranges.iter().find(|(b, e)| va >= *b && va < *e).map(|r| r.0).unwrap_or(self.base)
    }
    fn is_base(&self, va: u64) -> bool {
        self.ranges.iter().any(|r| r.0 == va)
    }
    fn bytes(&self, va: u64) -> Option<&[u8]> {
        self.sections.iter().find(|(a, d, _)| va >= *a && va < *a + d.len() as u64).map(|(a, d, _)| &d[(va - a) as usize..])
    }
    fn u8(&self, va: u64) -> Option<u8> {
        self.bytes(va).and_then(|b| b.first().copied())
    }
    fn u32(&self, va: u64) -> Option<u32> {
        self.bytes(va).filter(|b| b.len() >= 4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
    }
    fn is_code(&self, va: u64) -> bool {
        self.text.iter().any(|(a, e)| va >= *a && va < *e)
    }
}

struct Func {
    insns: BTreeMap<u64, Instruction>,
    leaders: BTreeSet<u64>,
    tables: BTreeMap<u64, Vec<u64>>, // indirect jmp address -> targets
    pads: BTreeSet<u64>,             // landing pads: where an exception resumes in this function
    /// 32-bit code: the bytes of the jump tables read (address and index tables), as (start, end)
    data: Vec<(u64, u64)>,
    /// 32-bit code: decoding met bytes that are no instruction, or left the code
    bad: bool,
    /// 32-bit code: soft entries that sit inside this function. Each is one more way into its body
    alts: BTreeSet<u64>,
    /// where a call or a system call returns to: a Linux app's function can be entered there (`c->resume`), as a
    /// forked process and a longjmp go on from a return address
    rets: BTreeSet<u64>,
}
impl Func {
    /// 32-bit code: `ip` is in one of the function's own jump tables. Decoding went on past a call that does not
    /// return (a throw) into the table that follows it: what it read there is no code, and it may cover the next
    /// function's first bytes (MOHAA's gamex86.dll has a function right after such a table)
    fn in_data(&self, ip: u64) -> bool {
        self.data.iter().any(|&(a, e)| a <= ip && ip < e)
    }
}

/// A jump into another lifted function: a call that does not come back here. With LIFTER_MUSTTAIL set, a tail call
/// (wasm's return_call), so that a chain of such jumps (an interpreter's handlers and its shared dispatch) does not
/// grow the host's stack; otherwise a call and a return.
/// LIFTER_MUSTTAIL=2: an indirect jump too (`jmp reg` with no table): the runtime finds the target's function
/// (rt_resolve, which tabc-pisco's runtime has) and the jump is a tail call to it.
fn musttail_indirect() -> bool {
    static M: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *M.get_or_init(|| std::env::var("LIFTER_MUSTTAIL").map(|v| v == "2").unwrap_or(false))
}
/// An ELF's segments that are not writable (va, end of their file bytes): a jump table in one cannot change while the
/// app runs, so its `jmp [idx*8+table]` may switch on the index (wasm's br_table) before it loads the target
fn ro_ranges<T>(f: impl FnOnce(&mut Vec<(u64, u64)>) -> T) -> T {
    static RO: std::sync::Mutex<Vec<(u64, u64)>> = std::sync::Mutex::new(Vec::new());
    f(&mut RO.lock().unwrap())
}
fn in_ro(a: u64, n: u64) -> bool {
    ro_ranges(|r| r.iter().any(|&(s, e)| a >= s && a.saturating_add(n) <= e))
}
/// LIFTER_INDEX_SWITCH=0: the jump tables of read-only memory dispatched on the loaded target only (as before)
fn index_switch() -> bool {
    static M: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *M.get_or_init(|| std::env::var("LIFTER_INDEX_SWITCH").map(|v| v != "0").unwrap_or(true))
}
/// LIFTER_NORETURN=0: no function declared noreturn (as before)
fn noreturn_on() -> bool {
    std::env::var("LIFTER_NORETURN").map(|v| v != "0").unwrap_or(true)
}
/// A lifted function's C that cannot return: one function (no soft entries, no parts), no `return` (tail calls and
/// AGAIN's way out are returns too), and its last statement a jump or a trap, so that it cannot run off its end.
/// Its ways out are calls that do not return themselves (exit's system call loop, a trap) or loops that never end.
fn noreturn_body(e: u64, b: &str) -> bool {
    let core: Vec<&str> = b.lines().filter(|l| !l.starts_with('#')).collect();
    let Some(first) = core.first() else { return false };
    if !first.starts_with(&format!("void f_{e:x}(Cpu*__restrict c){{")) || b.matches("Cpu*__restrict c").count() != 1 || b.contains(PIECE) { return false; }
    if b.contains("AGAIN(") || b.contains("AGAIN_F(") || b.contains("musttail") || b.contains("setjmp") { return false; }
    let by = b.as_bytes();
    let word = |i: usize, n: usize| (i == 0 || !(by[i - 1].is_ascii_alphanumeric() || by[i - 1] == b'_')) && by.get(i + n).is_none_or(|c| !(c.is_ascii_alphanumeric() || *c == b'_'));
    if b.match_indices("return").any(|(i, _)| word(i, 6)) { return false; }
    // the last statement before the closing brace
    let Some(last) = core.last() else { return false };
    if *last != "}" || core.len() < 2 { return false; }
    let prev = core[core.len() - 2].trim_end();
    let stmt = prev.rsplit(|ch| ch == ';' || ch == '{' || ch == '}').nth(1).unwrap_or("").trim();
    stmt.starts_with("goto L_") || stmt.starts_with("rt_trap(") || stmt.starts_with("rt_unimpl(")
}
/// LIFTER_RESUME_CLONE=1 on, =0 off; by default on with LIFTER_LOCAL_REGS, whose loops it makes fast (alone it changes
/// little and makes Doom's wasm 40 % larger)
fn resume_clone_on() -> bool {
    std::env::var("LIFTER_RESUME_CLONE").map(|v| v != "0").unwrap_or_else(|_| local_regs() != 0)
}
/// A Linux app's function is entered at any of its return addresses when `c->resume` says so (a forked process, a
/// longjmp). A return address inside a loop (a call in the loop) is then a second way into the loop: the loop is
/// irreducible, so clang does none of its loop work on it and WebAssembly's lowering turns it into a dispatch on a
/// label variable at each round (Doom's cmap_to_fb, CoreMark's core_bench_state). Such a function gets a copy,
/// `r_<addr>`, with the resume switch; `f_<addr>` itself calls the copy when `c->resume` is set, and its own loops
/// have one way in. The copy is the same C, so it does what the function would have done from that entry.
fn resume_clone(e: u64, b: &str) -> Option<String> {
    let sig = format!("void f_{e:x}(Cpu*__restrict c){{");
    let at = b.find(&sig)?;
    if b.matches("Cpu*__restrict c").count() != 1 || b.contains(PIECE) { return None; }
    const R0: &str = "if(__builtin_expect(c->resume!=0,0)){u64 at=c->resume;c->resume=0;RESUME_FLAGS();switch(at){";
    let r0 = b[at..].find(R0)? + at;
    let r1 = b[r0..].find("}rt_unimpl(at);}")? + r0 + "}rt_unimpl(at);}".len();
    if !b[r0..r1].contains("case 0x") { return None; }
    let head_len = b[r1..].find('\n').map(|k| r1 + k + 1)?;
    if !backend::has_loop(b, head_len) { return None; }
    let clone = format!("{}static __attribute__((noinline,cold)) void r_{e:x}(Cpu*__restrict c){{{}", &b[..at], &no_inline_calls(&b[at + sig.len()..]));
    let fast = format!("{}if(__builtin_expect(c->resume!=0,0)){{r_{e:x}(c);return;}}{}", &b[..r0], &b[r1..]);
    Some(format!("{clone}{fast}"))
}
/// LIFTER_AGAIN_CLONE: `f_<addr>`'s definition (the last one, which runs to the body's end) with its AGAIN head as a
/// copy `a_<addr>`, and in `f_<addr>` itself none: it calls the copy while `c->again` is set (entered again) or in its
/// first 64 calls
fn again_clone(e: u64, b: &str) -> Option<String> {
    let sig = format!("void f_{e:x}(Cpu*__restrict c){{");
    let at = b.rfind(&sig)?;
    if at > 0 && !b[..at].ends_with('\n') && !b[..at].ends_with('}') { return None; }
    if b.contains(PIECE) || b[at..].matches("Cpu*__restrict c").count() != 1 { return None; }
    const H0: &str = "AGAIN_HEAD();if(__builtin_expect(c->again!=0,0)){switch(AGAIN_ENTER()){";
    let h0 = b[at..].find(H0)? + at;
    let h1 = b[h0..].find("}rt_unimpl(0);}")? + h0 + "}rt_unimpl(0);}".len();
    // (the definition ends at its last line `}`; after it, the #defines that put R and AGAIN_SYNC back)
    let end = b[at..].rfind("\n}\n").map(|k| at + k + 3)?;
    let (def, trailer) = (&b[at..end], &b[end..]);
    let copy = format!("static __attribute__((noinline,cold)) void a_{e:x}(Cpu*__restrict c){{{}", no_inline_calls(&def[sig.len()..]));
    let gate = format!("{{static u32 n_;u32 k_=__atomic_load_n(&n_,__ATOMIC_RELAXED);if(__builtin_expect(c->again!=0||k_<64,0)){{__atomic_store_n(&n_,k_+1,__ATOMIC_RELAXED);a_{e:x}(c);return;}}}}");
    let tail = b[h1..end].replace("AGAIN_F(", "AGAIN_NO(").replace("AGAIN(", "AGAIN_NO(").replace("AGAIN_TICK();", "");
    Some(format!("{}{copy}{}{gate}{tail}{trailer}", &b[..at], &b[at..h0]))
}
/// The copy's calls (`;f_<addr>(c);`) as [[clang::noinline]] statements: it runs once per resume, so the inliner,
/// which a raised -inline-threshold makes fill it as much as the function itself (Doom: the copies were 45 % of the
/// code), leaves it alone. LIFTER_RESUME_INLINE=1: as the function.
fn no_inline_calls(b: &str) -> String {
    if std::env::var("LIFTER_RESUME_INLINE").is_ok_and(|v| v != "0") { return b.to_string(); }
    let mut o = String::with_capacity(b.len() + b.len() / 16);
    let mut rest = b;
    while let Some(k) = rest.find(";f_") {
        o.push_str(&rest[..k + 1]);
        let t = &rest[k + 1..];
        let hex = t[2..].bytes().take_while(|ch| ch.is_ascii_hexdigit()).count();
        if hex > 0 && t[2 + hex..].starts_with("(c);") { o.push_str("[[clang::noinline]]"); }
        rest = t;
    }
    o.push_str(rest);
    o
}
/// LIFTER_REGARGS=1 (experiment, with LIFTER_LOCAL_REGS; off by default): a register copy each way at a call (16
/// stores, 16 loads: most of a call's cost, explore-1209 calls2) is what the registers in rl cost. A plain function
/// (one body, not noreturn, no AGAIN) that a body with rl calls, directly or through such functions, gets a second
/// copy `u64 ra_<addr>(c, r0..r15)`: rl from its arguments; it returns rax and writes to c->r only the registers it
/// may write (regsets, less those it gives back: saved_regs). A body with rl calls it with rl and reads back those
/// registers. `f_<addr>` stays as it was (fn_ptrs, the runtime, the other bodies, resume: fork and longjmp go on
/// only through fn_ptrs, and every call of the memory ABI writes all of rl to c->r first). A function without rl has
/// its body with rl after RA_PART, for its copy. The files are as without the copies (their sizes before: else the
/// copies move functions to other files, and what clang inlines with them: CoreMark -13%). V8 passes 16 arguments
/// cheaply but returns many values slowly (explore-1209 abi/), so one value comes back.
/// Measured (explore-1209 JOURNAL): calls2 with LR=all heavy() 9.0 -> 4.9 ns; site config CoreMark +1.5..4%,
/// Doom and mb within noise; wasm +12..17% (LIFTER_REGARGS_MAX=8000). Not adopted.
/// Where a body's copy with rl starts (LIFTER_REGARGS), after the function's own body
const RA_PART: char = '\u{2}';
fn main_part(b: &str) -> &str { b.split(RA_PART).next().unwrap() }
/// LIFTER_REGARGS_MAX=<n>: the copy with rl only for a body of at most n bytes of C
fn regargs_max() -> usize { std::env::var("LIFTER_REGARGS_MAX").ok().and_then(|v| v.parse().ok()).unwrap_or(usize::MAX) }
fn regargs_on() -> bool { std::env::var("LIFTER_REGARGS").map(|v| v == "1").unwrap_or(false) }
fn regargs(lifted: &mut [(u64, String)], noret: &BTreeSet<u64>, rs: &std::collections::HashMap<u64, (u16, u16)>) -> BTreeMap<u64, u16> {
    const HEAD: &str = "#undef R\n#define R rl\n";
    const OUT: &str = "__builtin_memcpy(c->r,rl,sizeof rl);";
    const IN: &str = "__builtin_memcpy(rl,c->r,sizeof rl);";
    const R0: &str = "if(__builtin_expect(c->resume!=0,0)){u64 at=c->resume;c->resume=0;RESUME_FLAGS();switch(at){";
    // a body with rl (one with AGAIN starts with its AGAIN_SYNC)
    let rl_body = |b: &str| b.starts_with(HEAD) || b.starts_with(&format!("#undef AGAIN_SYNC\n#define AGAIN_SYNC() __builtin_memcpy(c->r,rl,sizeof rl)\n{HEAD}"));
    // the body with rl: the function itself's, or the one after RA_PART
    let lr = |b: &str| -> Option<(usize, usize)> { match b.find(RA_PART) { Some(k) => Some((k + RA_PART.len_utf8(), b.len())), None => b.starts_with(HEAD).then_some((0, b.len())) } };
    let ok = |e: u64, b: &str| b.starts_with(HEAD) && b.matches("Cpu*__restrict c").count() == 1 + b.contains(&format!("void r_{e:x}(Cpu*__restrict c){{")) as usize && !b.contains("AGAIN") && !b.contains(PIECE)
        && !noret.contains(&e) && b.contains(&format!("void f_{e:x}(Cpu*__restrict c){{"));
    let el: BTreeSet<u64> = lifted.iter().filter(|(e, b)| lr(b).is_some_and(|(x, y)| ok(*e, &b[x..y]))).map(|(e, _)| *e).collect();
    // (only those a body with rl calls: LIFTER_REGARGS_ALL=1 every one)
    let el: BTreeSet<u64> = if std::env::var("LIFTER_REGARGS_ALL").is_ok_and(|v| v == "1") { el } else {
        let callees = |b: &str| -> Vec<u64> {
            let mut v = Vec::new();
            for (k, _) in b.match_indices(&format!("{OUT}f_")) {
                let t = &b[k + OUT.len() + 2..];
                let hex = t.bytes().take_while(|ch| ch.is_ascii_hexdigit()).count();
                if let Ok(h) = u64::from_str_radix(&t[..hex], 16) { if el.contains(&h) && t[hex..].starts_with(&format!("(c);{IN}")) { v.push(h); } }
            }
            v
        };
        let by: std::collections::HashMap<u64, &String> = lifted.iter().map(|(e, b)| (*e, b)).collect();
        let mut called = BTreeSet::new();
        let mut work: Vec<u64> = lifted.iter().filter(|(_, b)| rl_body(b)).flat_map(|(_, b)| callees(b)).collect();
        while let Some(h) = work.pop() {
            if !called.insert(h) { continue; }
            let b = by[&h]; let (x, y) = lr(b).unwrap();
            work.extend(callees(&b[x..y]));
        }
        called
    };
    let wr = |e: u64| rs.get(&e).map_or(0xFFFF, |m| m.1) & !1;
    let args: String = (0..16).map(|k| format!(",rl[{k}]")).collect();
    // the calls of an eligible function from a body with rl
    let calls = |b: &str| -> String {
        let mut o = String::with_capacity(b.len());
        let mut rest = b;
        let pat = format!("{OUT}f_");
        while let Some(k) = rest.find(&pat) {
            let t = &rest[k + pat.len()..];
            let hex = t.bytes().take_while(|ch| ch.is_ascii_hexdigit()).count();
            let tail = format!("(c);{IN}");
            match u64::from_str_radix(&t[..hex], 16) {
                Ok(h) if hex > 0 && el.contains(&h) && t[hex..].starts_with(&tail) => {
                    o.push_str(&rest[..k]);
                    write!(o, "rl[0]=ra_{h:x}(c{args});").unwrap();
                    let m = wr(h);
                    for r in 1..16 { if m >> r & 1 != 0 { write!(o, "rl[{r}]=c->r[{r}];").unwrap(); } }
                    rest = &t[hex + tail.len()..];
                }
                _ => { o.push_str(&rest[..k + pat.len()]); rest = t; }
            }
        }
        o.push_str(rest);
        o
    };
    let mut n = BTreeMap::new();
    for (e, whole) in lifted.iter_mut() {
        // (a body without rl: as it was, without its copy with rl)
        let k = whole.find(RA_PART);
        if whole.contains(PIECE) || (k.is_none() && !rl_body(whole)) { continue; }
        if !el.contains(e) { if let Some(k) = k { whole.truncate(k); } else { *whole = calls(whole); } continue; }
        let e = *e;
        let (main, b) = match k { Some(k) => (whole[..k].to_string(), whole[k + RA_PART.len_utf8()..].to_string()), None => (String::new(), whole.clone()) };
        let b = b.as_str();
        let sig = format!("void f_{e:x}(Cpu*__restrict c){{");
        let at = b.find(&sig).unwrap();
        // the resume switch, or resume_clone's call of the copy with it
        let cl = format!("if(__builtin_expect(c->resume!=0,0)){{r_{e:x}(c);return;}}");
        let res = b[at..].find(R0).map(|r| r + at).and_then(|r0| b[r0..].find("}rt_unimpl(at);}").map(|r1| (r0, r0 + r1 + "}rt_unimpl(at);}".len())))
            .or_else(|| b[at..].find(&cl).map(|r| (r + at, r + at + cl.len())));
        // f_<addr> as it was (its calls as below, if with rl), then the function of registers as arguments
        let mut o = if k.is_some() { main } else { calls(b) };
        let pre = if b.starts_with(HEAD) { HEAD } else { "" };
        let mut fast = String::from(pre);
        write!(fast, "u64 ra_{e:x}(Cpu*__restrict c{}){{", (0..16).map(|k| format!(",u64 p{k}")).collect::<String>()).unwrap();
        let mut body = match res { Some((r0, r1)) => format!("{}{}", &b[at + sig.len()..r0], &b[r1..]), None => b[at + sig.len()..].to_string() };
        let pl: String = (0..16).map(|k| format!("p{k}")).collect::<Vec<_>>().join(",");
        assert!(body.contains(&format!("u64 rl[16];{IN}")), "rl's fill in 0x{e:x}");
        body = body.replacen(&format!("u64 rl[16];{IN}"), &format!("u64 rl[16]={{{pl}}};"), 1);
        let m = wr(e);
        let st: String = (1..16).filter(|r| m >> r & 1 != 0).map(|r| format!("c->r[{r}]=rl[{r}];")).collect();
        body = body.replace(&format!("{OUT}return;"), &format!("{st}return rl[0];"));
        assert!(!body.contains("return;"), "a return of 0x{e:x} without its copy");
        fast.push_str(&calls(&body));
        o.push_str(&fast);
        *whole = o;
        n.insert(e, m);
    }
    n
}
/// LIFTER_SPLIT_GRAPH=1: --split puts a function in the file of the functions that call it (so that clang may inline it)
fn split_graph_on() -> bool {
    std::env::var("LIFTER_SPLIT_GRAPH").map(|v| v != "0").unwrap_or(false)
}
/// Clusters of functions joined by their direct calls, smallest callees first, none past about 1.5 files' worth of C
/// (union-find): function -> its cluster's root. Bodies in parts (PIECE) stay out.
fn split_graph(lifted: &[(u64, String)], parts: usize) -> BTreeMap<u64, u64> {
    let size: BTreeMap<u64, usize> = lifted.iter().filter(|(_, b)| !b.contains(PIECE)).map(|(e, b)| (*e, b.len())).collect();
    let total: usize = size.values().sum();
    let cap = total * 3 / (2 * parts);
    let mut edges: Vec<(usize, u64, u64)> = Vec::new();
    for (e, b) in lifted {
        if !size.contains_key(e) { continue; }
        let mut i = 0;
        while let Some(k) = b[i..].find("f_") {
            let at = i + k + 2;
            let hex: String = b[at..].chars().take_while(|c| c.is_ascii_hexdigit()).collect();
            i = at + hex.len();
            if !b[i..].starts_with("(c)") && !(b[..at].ends_with("ra_") && b[i..].starts_with("(c,rl[0]")) { continue; }
            if let Ok(t) = u64::from_str_radix(&hex, 16) { if t != *e { if let Some(&n) = size.get(&t) { edges.push((n, *e, t)); } } }
        }
    }
    edges.sort();
    edges.dedup();
    let mut up: BTreeMap<u64, u64> = size.keys().map(|&e| (e, e)).collect();
    let mut csize = size.clone();
    fn root(up: &mut BTreeMap<u64, u64>, mut x: u64) -> u64 { while up[&x] != x { let p = up[&up[&x]]; up.insert(x, p); x = p; } x }
    for (_, a, b) in edges {
        let (ra, rb) = (root(&mut up, a), root(&mut up, b));
        if ra == rb || csize[&ra] + csize[&rb] > cap { continue; }
        up.insert(rb, ra);
        let n = csize[&rb]; *csize.get_mut(&ra).unwrap() += n;
    }
    let keys: Vec<u64> = up.keys().copied().collect();
    keys.into_iter().map(|e| (e, root(&mut up, e))).collect()
}
/// `pass`: the target reads the flags before it writes them (flags_in): they go in the Cpu (`c->jf`) first.
fn tail_jump(t: u64, dos: bool, pass: bool) -> String {
    static MUSTTAIL: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    let save_flags = if dos { "c->eflags=eflags_get(c,&f);" } else if pass { "c->jf=f;" } else { "" };
    if *MUSTTAIL.get_or_init(|| std::env::var_os("LIFTER_MUSTTAIL").is_some()) {
        format!("{save_flags}__attribute__((musttail)) return f_{t:x}(c);")
    } else {
        format!("{save_flags}f_{t:x}(c);return;")
    }
}
/// A near branch or call with its target in the instruction (far ones exist in 32-bit code).
fn is_near(i: &Instruction) -> bool {
    matches!(i.op_kind(0), OpKind::NearBranch16 | OpKind::NearBranch32 | OpKind::NearBranch64)
}

/// The bound of a jump table's index: `cmp I,N` then ja / jae (N+1 or N entries) among the instructions before
/// the load (`prev`, closest first); I may reach the load through copies, or be masked by an `and`.
fn table_bound(prev: &[&Instruction], load_ip: u64, index: Register) -> Option<u64> {
    let mut bound = None;
    let mut names = vec![index];
    let mut mems: Vec<(Register, Register, u32, u64)> = Vec::new(); // memory the index was loaded from
    let mut seen_load = false;
    let same_mem = |i: &Instruction, m: &(Register, Register, u32, u64)| i.memory_base() == m.0 && i.memory_index() == m.1 && i.memory_index_scale() == m.2 && i.memory_displacement64() == m.3;
    // the index's copies first (a copy may come before the compare), then the compare on any of them
    for _ in 0..3 {
        let mut seen = false;
        for i in prev {
            if i.ip() == load_ip { seen = true; continue; }
            if !seen { continue; }
            if matches!(i.mnemonic(), Mnemonic::Mov | Mnemonic::Movzx | Mnemonic::Movsxd | Mnemonic::Movsx) && i.op_kind(0) == OpKind::Register && names.contains(&i.op0_register().full_register()) {
                if i.op_kind(1) == OpKind::Register && !names.contains(&i.op_register(1).full_register()) { names.push(i.op_register(1).full_register()); }
                else if i.op_kind(1) == OpKind::Memory { mems.push((i.memory_base(), i.memory_index(), i.memory_index_scale(), i.memory_displacement64())); }
            }
        }
    }
    for (k, i) in prev.iter().enumerate() {
        if i.ip() == load_ip { seen_load = true; continue; }
        if !seen_load { continue; }
        let on_index = i.op_kind(0) == OpKind::Register && names.contains(&i.op0_register().full_register());
        let on_mem = i.op_kind(0) == OpKind::Memory && mems.iter().any(|m| same_mem(i, m));
        if i.mnemonic() == Mnemonic::And && on_index && is_imm(i.op_kind(1)) && i.immediate(1) < 4096 {
            bound = Some(i.immediate(1) + 1); // `and I, 2^k-1`: the index is masked into range
            break;
        }
        if i.mnemonic() == Mnemonic::Cmp && (on_index || on_mem) && is_imm(i.op_kind(1)) {
            // the guard is a compare whose flags a conditional branch reads, or a `cmov` (a clamp: `cmp ebx,6; lea
            // ecx,[ebx-4]; cmovb ecx,ebx`), before anything writes them. One whose flags only a `setcc` reads is not
            // (Doom's EV_DoFloor: `cmp edx,9; setne r13b; shl r13d,19` on the index's first copy, its guard
            // `cmp r12d,12; ja` on another): it is passed over, and the bound looked for further on, or by guard_bound
            let (mut after, mut guards) = (None, false);
            for j in prev[..k].iter().rev() {
                if j.flow_control() == FlowControl::ConditionalBranch { after = Some(j.mnemonic()); guards = true; break; }
                if matches!(j.mnemonic(), Mnemonic::Cmova | Mnemonic::Cmovae | Mnemonic::Cmovb | Mnemonic::Cmovbe | Mnemonic::Cmovl | Mnemonic::Cmovle | Mnemonic::Cmovg | Mnemonic::Cmovge) { guards = true; break; }
                if arith_flags_modified(j) || j.flow_control() != FlowControl::Next { break; }
            }
            if !guards && k > 0 { continue; }
            // the branch after it says whether N is in range
            bound = Some(match after { Some(Mnemonic::Jae) | Some(Mnemonic::Jb) => i.immediate(1), _ => i.immediate(1) + 1 });
            break;
        }
    }
    bound
}

/// A `switch` compiled to `jmp reg`. Forms seen:
/// - relative: `lea B,[rip+T] ... movsxd R,[B+I*4]; add R,B; jmp R` (LLVM, GCC; B may be set far earlier);
/// - image-relative (MSVC): `lea B,[__ImageBase] ... mov R32,[B+I*4+rva]; add R,B; jmp R`, or `add B,R; jmp B`.
/// The bound comes from the `cmp I,N; ja` before it; without one, entries are read while they land in the function.
/// The bound of a jump table whose block is reached by a branch from far away (GCC puts the table's block at the end
/// of the function: `cmp I,N; jbe <block>` near its start): the compare before a conditional branch to the block.
// whether the arithmetic flags may be read at t before all of them are written (a loop's carry, kept from one turn
// to the next): the code from t, up to 64 instructions, through direct jumps; a call ends it (no compiler reads the
// flags a call leaves), anything else (an indirect jump, a return) counts as a read
// whether an instruction writes one of the arithmetic flags (OF SF ZF AF CF PF). iced counts the x87 condition codes
// C0-C3 among an instruction's flags too, and nearly every x87 instruction writes C1: `cmp eax,5; fild ...; fstp ...;
// ja` is still a compare and its branch (MOHAA's switch at 0x4e78fc, whose bound was lost so)
fn arith_flags_modified(i: &Instruction) -> bool {
    use iced_x86::RflagsBits as R;
    i.rflags_modified() & (R::OF | R::SF | R::ZF | R::AF | R::CF | R::PF) != 0
}
fn flags_live_at(insns: &BTreeMap<u64, Instruction>, t: u64) -> bool {
    use iced_x86::RflagsBits as R;
    const ALL: u32 = R::OF | R::SF | R::ZF | R::AF | R::CF | R::PF;
    let (mut at, mut written) = (t, 0u32);
    for _ in 0..64 {
        let Some(i) = insns.get(&at) else { return true };
        if i.rflags_read() & ALL & !written != 0 { return true; }
        written |= i.rflags_modified() & ALL;
        if written == ALL { return false; }
        at = match i.flow_control() {
            FlowControl::Next => i.next_ip(),
            FlowControl::Call => return false,
            FlowControl::UnconditionalBranch if is_near(i) => i.near_branch_target(),
            _ => return true,
        };
    }
    true
}
/// The entries (a function's, or a soft entry inside one) whose code may read an arithmetic flag before it writes it:
/// the flags a jump from another lifted function leaves there. MSVC's shrink-wrapping makes a chunk of a function an
/// entry of its own (its own .pdata entry, its unwind information chained), entered by the function's `jcc` or `jmp`
/// after a compare it reads (ezFoundation's ReplaceSubString: `cmp ebp,r12d; jne chunk` ... `chunk: mov
/// [rsp+0x70],r14; jbe`). A jump there passes the flags in the Cpu, and the entry starts from them (LF4). Since LF5 a
/// chained chunk is its function's code, so this is left for the entries something else made (a jump from another
/// function, a chunk its function does not reach).
/// A path ends at a call (it passes no flags, and no compiler reads the ones it leaves), a return, a jump through a
/// pointer with no table (a tail call), a trap; a jump into another entry reads what that entry reads, so the set is
/// grown until it holds. The direction flag is left out (64-bit code keeps it clear; 32-bit code's is 0 at an entry
/// as before).
fn flags_in(funcs: &BTreeMap<u64, Func>, entries: &BTreeSet<u64>, cut: &BTreeSet<u64>) -> BTreeSet<u64> {
    use iced_x86::RflagsBits as R;
    const ALL: u32 = R::OF | R::SF | R::ZF | R::AF | R::CF | R::PF;
    enum Out { Read, Not, Waits }
    // whether the code from `start` reads a flag first: through this function's code as the emitter lays it out
    // (a branch inside to a label, a branch or a fall-through out to another entry); Waits: only if an entry it
    // jumps to does
    let reads = |e: u64, f: &Func, start: u64, live: &BTreeSet<u64>| -> Out {
        let mut seen: std::collections::HashSet<(u64, u32)> = std::collections::HashSet::new();
        let mut todo = vec![(start, 0u32)];
        let mut waits = false;
        while let Some((at, written)) = todo.pop() {
            if !seen.insert((at, written)) { continue; }
            let Some(i) = f.insns.get(&at) else { continue };
            if matches!(i.flow_control(), FlowControl::Call | FlowControl::IndirectCall) { continue; }
            if i.rflags_read() & ALL & !written != 0 { return Out::Read; }
            let written = written | (i.rflags_modified() & ALL);
            if written == ALL { continue; }
            // (address, how): 0 runs on into it, 1 a branch (to a label of this function not cut by an entry, else to
            // another entry), 2 a case of a table (to any label of this function), as `func` and `insn` emit them
            let mut next: Vec<(u64, u8)> = Vec::new();
            match i.flow_control() {
                FlowControl::Next => next.push((i.next_ip(), 0)),
                FlowControl::ConditionalBranch => { next.push((i.next_ip(), 0)); if is_near(i) { next.push((i.near_branch_target(), 1)); } }
                FlowControl::UnconditionalBranch if is_near(i) => next.push((i.near_branch_target(), 1)),
                FlowControl::IndirectBranch => if let Some(ts) = f.tables.get(&at) { next.extend(ts.iter().map(|&t| (t, 2))); },
                _ => {}
            }
            for (t, how) in next {
                let inside = f.insns.contains_key(&t) && match how { 0 => true, 1 => f.leaders.contains(&t) && (t == e || !cut.contains(&t)), _ => f.leaders.contains(&t) };
                if inside { todo.push((t, written)); }
                else if entries.contains(&t) { if live.contains(&t) { return Out::Read; } waits = true; }
            }
        }
        if waits { Out::Waits } else { Out::Not }
    };
    let mut live = BTreeSet::new();
    let mut waiting: Vec<(u64, u64)> = Vec::new();   // (function, start)
    for (&e, f) in funcs {
        for start in std::iter::once(e).chain(f.alts.iter().copied()) {
            match reads(e, f, start, &live) { Out::Read => { live.insert(start); } Out::Waits => waiting.push((e, start)), Out::Not => {} }
        }
    }
    loop {
        let before = live.len();
        waiting.retain(|&(e, start)| match reads(e, &funcs[&e], start, &live) { Out::Read => { live.insert(start); false } Out::Waits => true, Out::Not => false });
        if live.len() == before { break; }
    }
    live
}
fn table_bound_by_branch(insns: &BTreeMap<u64, Instruction>, load: &Instruction, index: Register) -> Option<u64> {
    table_bound_by_jump(insns, load, index, false)
}
/// The same, `jmp` too when `uncond`: MSVC's cold chunk of a function is entered by a `jmp` from the function after
/// its `cmp I,N; ja default` (d3dcompiler_47: `cmp; ja; jmp chunk`, the chunk `cdqe; mov ecx,[r8+rax*4+tab]; ...`)
fn table_bound_by_jump(insns: &BTreeMap<u64, Instruction>, load: &Instruction, index: Register, uncond: bool) -> Option<u64> {
    // the block's start: back from the load while the instruction before falls through to the next one
    let mut start = load.ip();
    for (_, i) in insns.range(..load.ip()).rev() {
        if i.next_ip() != start || !matches!(i.flow_control(), FlowControl::Next | FlowControl::Call) { break; }
        start = i.ip();
    }
    for (_, j) in insns.iter() {
        let branch = j.flow_control() == FlowControl::ConditionalBranch || (uncond && j.flow_control() == FlowControl::UnconditionalBranch && is_near(j));
        if !branch || j.near_branch_target() != start { continue; }
        let prev: Vec<&Instruction> = std::iter::once(load).chain(std::iter::once(j)).chain(insns.range(..j.ip()).rev().take(16).map(|(_, i)| i)).collect();
        if let Some(b) = table_bound(&prev, load.ip(), index) { return Some(b); }
    }
    None
}
/// The bound of `index` at `at` along the one path that leads there: back while each instruction has a single way in
/// (the one before it falling through, or one branch to it), through branches from far away and a cold chunk's entry,
/// then forward over it: copies of a value share its bound, a `cmp R,N` (or `cmp R,S`, S a constant) and the way
/// its branch went bound R. d3dcompiler_47's switches split by a binary search (`mov eax,r8d; cmp r8d,0x151; jbe X`
/// ... `X: je; cmp eax,0xd4; ja default; movzx eax,byte [r10+r8+itab]`), its compare against a register set to a
/// constant (`mov esi,8` ... `cmp ecx,esi; ja`).
fn path_bound(insns: &BTreeMap<u64, Instruction>, at: &Instruction, index: Register) -> Option<u64> {
    let mut path: Vec<&Instruction> = Vec::new();
    let mut cur = at.ip();
    for _ in 0..256 {
        let mut preds: Vec<&Instruction> = insns.range(..cur).next_back().map(|(_, p)| p)
            .filter(|p| p.next_ip() == cur && matches!(p.flow_control(), FlowControl::Next | FlowControl::Call | FlowControl::IndirectCall | FlowControl::ConditionalBranch)).into_iter().collect();
        for (_, b) in insns.iter() {
            if matches!(b.flow_control(), FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch) && is_near(b) && b.near_branch_target() == cur && !preds.iter().any(|p| p.ip() == b.ip()) { preds.push(b); }
        }
        if preds.len() != 1 { break; }
        path.push(preds[0]);
        cur = preds[0].ip();
    }
    path.reverse();
    let mut info = InstructionInfoFactory::new();
    let (mut class, mut next): (std::collections::HashMap<Register, u32>, u32) = (std::collections::HashMap::new(), 0);
    let mut konst: std::collections::HashMap<u32, u64> = std::collections::HashMap::new();
    let mut bound: std::collections::HashMap<u32, u64> = std::collections::HashMap::new();
    let mut fresh = |class: &mut std::collections::HashMap<Register, u32>, r: Register| { next += 1; class.insert(r, next); next };
    for (k, i) in path.iter().enumerate() {
        if i.mnemonic() == Mnemonic::Cmp && i.op_kind(0) == OpKind::Register && k + 2 < path.len() + 1 {
            let n = if is_imm(i.op_kind(1)) { Some(i.immediate(1) & 0xFFFF_FFFF) } else if i.op_kind(1) == OpKind::Register {
                class.get(&i.op_register(1).full_register()).and_then(|c| konst.get(c)).copied() } else { None };
            let (Some(j), Some(n)) = (path.get(k + 1), n) else { continue };
            let after = path.get(k + 2).map_or(at.ip(), |a| a.ip());
            if j.flow_control() != FlowControl::ConditionalBranch || j.near_branch_target() == j.next_ip() { continue; }
            let taken = after == j.near_branch_target();
            if !taken && after != j.next_ip() { continue; }
            let b = match (j.mnemonic(), taken) {
                (Mnemonic::Ja, false) | (Mnemonic::Jbe, true) => Some(n),
                (Mnemonic::Jae, false) | (Mnemonic::Jb, true) if n > 0 => Some(n - 1),
                _ => None,
            };
            if let Some(b) = b {
                let r = i.op0_register().full_register();
                let c = match class.get(&r) { Some(&c) => c, None => fresh(&mut class, r) };
                let e = bound.entry(c).or_insert(b);
                *e = (*e).min(b);
            }
            continue;
        }
        if matches!(i.mnemonic(), Mnemonic::Cdqe | Mnemonic::Nop) || matches!(i.flow_control(), FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch) { continue; }
        let reg_copy = matches!(i.mnemonic(), Mnemonic::Mov | Mnemonic::Movsxd) && i.op_count() == 2 && i.op_kind(0) == OpKind::Register && i.op_kind(1) == OpKind::Register && i.op_register(1).size() >= 4;
        if reg_copy {
            let src = i.op_register(1).full_register();
            let c = match class.get(&src) { Some(&c) => c, None => fresh(&mut class, src) };
            class.insert(i.op0_register().full_register(), c);
            continue;
        }
        if i.mnemonic() == Mnemonic::Mov && i.op_kind(0) == OpKind::Register && is_imm(i.op_kind(1)) {
            let c = fresh(&mut class, i.op0_register().full_register());
            konst.insert(c, i.immediate(1));
            continue;
        }
        if matches!(i.flow_control(), FlowControl::Call | FlowControl::IndirectCall) {
            for r in [Register::RAX, Register::RCX, Register::RDX, Register::R8, Register::R9, Register::R10, Register::R11] { fresh(&mut class, r); }
            continue;
        }
        let written: Vec<Register> = info.info(i).used_registers().iter().filter(|u| matches!(u.access(), OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite)).map(|u| u.register().full_register()).collect();
        for r in written { fresh(&mut class, r); }
    }
    let b = class.get(&index).and_then(|c| bound.get(c)).copied()?;
    (b < 4096).then_some(b + 1)
}
/// The bound of a table whose index was copied through memory the compare does not name (GCC at -O2 with the index
/// spilt twice: `cmp dword [rsp-0x1c],5; ja default; mov r10,[rsp-8]; movsxd r10,[rbx+r10*4]`): the `cmp X,N` and
/// `ja` / `jae` that guard the load, a few instructions before it. A bound too large is safe: every entry must land
/// in code, or the table is not taken.
fn guard_bound(prev: &[&Instruction], load_ip: u64) -> Option<u64> {
    let at = prev.iter().position(|i| i.ip() == load_ip)?;
    for k in at + 1..(at + 6).min(prev.len()) {
        let j = prev[k];
        if !matches!(j.mnemonic(), Mnemonic::Ja | Mnemonic::Jae) { if j.flow_control() != FlowControl::Next { return None; } continue; }
        let c = prev.get(k + 1)?;
        if c.mnemonic() != Mnemonic::Cmp || !is_imm(c.op_kind(1)) || c.immediate(1) >= 4096 { return None; }
        return Some(if j.mnemonic() == Mnemonic::Jae { c.immediate(1) } else { c.immediate(1) + 1 });
    }
    None
}
/// A `switch` of code that is not position-independent (a static Linux program): `jmp [I*8+T]`, T a table of
/// absolute addresses in data. Bounded by the `cmp I,N; ja` before it, else read while the entries land between the
/// function's start and the next function a symbol names.
fn jump_table_abs64(img: &Image, insns: &BTreeMap<u64, Instruction>, jmp: &Instruction, entry: u64) -> Option<Vec<u64>> {
    if jmp.op0_kind() != OpKind::Memory || jmp.memory_base() != Register::None || jmp.memory_index() == Register::None || jmp.memory_index_scale() != 8 || !matches!(jmp.segment_prefix(), Register::None | Register::DS) {   // (DS: `notrack`, CET's)
        return None;
    }
    let table = jmp.memory_displacement64();
    if img.is_code(table) { return None; }
    let prev: Vec<&Instruction> = std::iter::once(jmp).chain(insns.range(..jmp.ip()).rev().take(32).map(|(_, i)| i)).collect();
    let bound = table_bound(&prev, jmp.ip(), jmp.memory_index().full_register()).or_else(|| table_bound_by_branch(insns, jmp, jmp.memory_index().full_register()));
    let end = img.seeds.iter().copied().find(|&s| s > entry).unwrap_or(u64::MAX);
    let mut out = Vec::new();
    for k in 0..bound.unwrap_or(1024).min(4096) {
        let Some(b) = img.bytes(table + 8 * k) else { break };
        if b.len() < 8 { break; }
        let t = u64::from_le_bytes(b[..8].try_into().unwrap());
        if !img.is_code(t) || (bound.is_none() && (t < entry || t >= end)) { if bound.is_some() { return None; } break; }
        out.push(t);
    }
    if out.is_empty() { None } else { Some(out) }
}
/// The data addresses the code names (`lea R,[rip+X]`, any rip-relative operand), outside the code: where each
/// object starts, a table's end being where the next one starts. Found once per image by a linear sweep.
fn data_refs(img: &Image) -> std::sync::Arc<BTreeSet<u64>> {
    static CACHE: std::sync::Mutex<Vec<(u64, std::sync::Arc<BTreeSet<u64>>)>> = std::sync::Mutex::new(Vec::new());
    let key = img.text.first().map_or(0, |t| t.0);
    let mut c = CACHE.lock().unwrap();
    if let Some((_, r)) = c.iter().find(|(k, _)| *k == key) { return r.clone(); }
    let mut out = BTreeSet::new();
    for &(lo, hi) in &img.text {
        let Some(b) = img.bytes(lo) else { continue };
        let b = &b[..b.len().min((hi - lo) as usize)];
        let mut d = Decoder::with_ip(img.bits, b, lo, DecoderOptions::NONE);
        let mut i = Instruction::default();
        while d.can_decode() {
            d.decode_out(&mut i);
            if i.is_ip_rel_memory_operand() { let t = i.ip_rel_memory_address(); if !img.is_code(t) { out.insert(t); } }
        }
    }
    let r = std::sync::Arc::new(out);
    c.push((key, r.clone()));
    r
}

/// A jump table: its targets and whether it is sure (see jump_table_nth). `chunk`: `insns` are the jump's function's and its chunk
/// family's (chunk_context): the bound may come from a `jmp` into the jump's block
fn jump_table_any(img: &Image, insns: &BTreeMap<u64, Instruction>, jmp: &Instruction, range: Option<(u64, u64)>, chunk: bool) -> Option<(Vec<u64>, bool)> {
    // the table's base may be set on another path than the closest `lea` before the load (GCC: a loop whose table
    // base is set before it, an error path's `lea` of the same register in between): each in turn, the first
    // whose entries all land in code
    // (a table another function found under a bound is taken before one read here without: see bounded_tables)
    match (0..4).find_map(|nth| jump_table_nth(img, insns, jmp, range, nth, chunk)) {
        Some((t, true)) => Some((t, true)),
        found => bounded_tables(|m| m.get(&jmp.ip()).cloned()).map(|t| (t, true)).or(found),
    }
}
/// The tables found under a bound, by their jump's address. MSVC splits a function into chunks, each with an
/// exception-table entry of its own, and each is lifted as a function: the chunk whose code holds the `jmp` may not
/// hold the `cmp I,N; ja` that bounds it, or the `lea B,[__ImageBase]` (Lua's luaV_execute, zlib's inflate). The
/// function that starts at the first chunk runs on into the next and finds the table; the others take it from here.
/// Its entries are addresses, the same whichever function reads them.
fn bounded_tables<T>(f: impl FnOnce(&mut BTreeMap<u64, Vec<u64>>) -> T) -> T {
    static TABLES: std::sync::Mutex<BTreeMap<u64, Vec<u64>>> = std::sync::Mutex::new(BTreeMap::new());
    f(&mut TABLES.lock().unwrap())
}
/// The table and whether it is sure: read under a bound a compare or an index table gives, not while its entries
/// looked like code.
fn jump_table_nth(img: &Image, insns: &BTreeMap<u64, Instruction>, jmp: &Instruction, range: Option<(u64, u64)>, nth: usize, chunk: bool) -> Option<(Vec<u64>, bool)> {
    let target = jmp.op0_register().full_register();
    // the instructions before the jump in its block and the ones that fall into it: not past an unconditional jump
    // or a return, after which what comes before in memory is another path (libart's std::sort: the table's block
    // follows a `jmp`, and a compare above it bounded the table at 2; its bound is the branch's into the block)
    let prev_all: Vec<&Instruction> = insns.range(..jmp.ip()).rev().take(64).map(|(_, i)| i).collect();
    // (its basic block: back to the first instruction a branch goes to, which is the block's first; ART's verifier
    // reaches its opcode switch's block from compares of other values)
    let targets: BTreeSet<u64> = insns.values().filter(|i| matches!(i.op0_kind(), OpKind::NearBranch64 | OpKind::NearBranch32)).map(|i| i.near_branch_target()).collect();
    let mut prev_block: Vec<&Instruction> = Vec::new();
    for i in prev_all.iter().copied() {
        if matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::Return | FlowControl::IndirectBranch) { break; }
        prev_block.push(i);
        if targets.contains(&i.ip()) { break; }
    }
    let prev = prev_all.clone();
    // the load of the entry into R (or its 32-bit part) and the register it was rebased with
    let mut load = None;
    let mut add_base = None;
    // `lea (%X,%Y,1),%T`: the entry was loaded into X or Y, and the other is the base (bionic's strncmp:
    // `movslq (%r10,%r9,4),%r9; lea (%r10,%r9,1),%r10; jmp *%r10`)
    let mut pair: Option<(Register, Register)> = None;
    // `add T,X; jmp T` with the entry loaded into X and T the base (MSVC's CRT memset: `lea r9,[__ImageBase];
    // mov eax,[r9+r8*4+rva]; add r9,rax; ...; jmp r9`): X until something else writes it
    let mut other: Option<Register> = None;
    for i in &prev {
        if let Some(x) = other.filter(|_| load.is_none()) {
            if i.op_count() >= 1 && i.op_kind(0) == OpKind::Register && i.op0_register().full_register() == x {
                if i.mnemonic() == Mnemonic::Mov && i.op0_register().size() == 4 && i.op_kind(1) == OpKind::Memory && i.memory_index() != Register::None && i.memory_index_scale() == 4
                    && i.memory_base().full_register() == target {
                    add_base = Some(target);
                    load = Some(**i);
                    break;
                }
                other = None;
            }
        }
        if let Some((x, y)) = pair {
            if load.is_none() && i.mnemonic() == Mnemonic::Movsxd && i.op_count() == 2 && i.op_kind(0) == OpKind::Register && i.op_kind(1) == OpKind::Memory
                && i.memory_index() != Register::None && i.memory_index_scale() == 4 && (i.op0_register().full_register() == x || i.op0_register().full_register() == y) {
                add_base = Some(if i.op0_register().full_register() == x { y } else { x });
                load = Some(**i);
                break;
            }
            continue;
        }
        if i.op_count() >= 1 && i.op_kind(0) == OpKind::Register && i.op0_register().full_register() == target {
            if i.mnemonic() == Mnemonic::Lea && add_base.is_none() && load.is_none() && !i.is_ip_rel_memory_operand() && i.memory_displacement64() == 0 && i.memory_index_scale() == 1
                && i.memory_index() != Register::None && i.memory_base() != Register::None && i.memory_base().full_register() == target && i.memory_index().full_register() != target {
                pair = Some((i.memory_base().full_register(), i.memory_index().full_register()));
                continue;
            }
            match i.mnemonic() {
                Mnemonic::Add if i.op_kind(1) == OpKind::Register && add_base.is_none() && load.is_none() => {
                    add_base = Some(i.op_register(1).full_register());
                    other = add_base;
                }
                // the same add as a `lea` (bionic's hand-written string functions: `movslq (%r11,%rdx,4),%rcx;
                // lea (%r11,%rcx,1),%rcx; jmp *%rcx`): the other register is the base
                Mnemonic::Lea if add_base.is_none() && load.is_none() && !i.is_ip_rel_memory_operand() && i.memory_displacement64() == 0 && i.memory_index_scale() == 1
                    && i.memory_index() != Register::None && (i.memory_base().full_register() == target || i.memory_index().full_register() == target) =>
                    add_base = Some(if i.memory_base().full_register() == target { i.memory_index().full_register() } else { i.memory_base().full_register() }),
                Mnemonic::Movsxd | Mnemonic::Mov if i.op_kind(1) == OpKind::Memory && i.memory_index() != Register::None && i.memory_index_scale() == 4 => {
                    load = Some(**i);
                    break;
                }
                // a table of absolute addresses read into the register (GCC's computed goto: Lua's dispatch,
                // `lea rcx,[rip+T]; and eax,0x7f; mov rax,[rcx+rax*8]; jmp rax`)
                Mnemonic::Mov if i.op_kind(1) == OpKind::Memory && i.memory_index() != Register::None && i.memory_index_scale() == 8 && add_base.is_none() => {
                    load = Some(**i);
                    break;
                }
                _ => {}
            }
        }
    }
    let dbg = std::env::var_os("LIFTER_DEBUG_JMP").map(|v| u64::from_str_radix(v.to_str().unwrap_or(""), 16).unwrap_or(0)) == Some(jmp.ip());
    if dbg { eprintln!("jmp 0x{:x} (nth {nth}): load {:?}; before it {:?}", jmp.ip(), load.map(|l| l.ip()), prev.iter().take(6).map(|i| format!("{:x} {}", i.ip(), i)).collect::<Vec<_>>()); }
    let load = load?;
    let base_reg = load.memory_base().full_register();
    let index = load.memory_index().full_register();
    // where the base register points: the closest `lea base,[rip+X]` before the load in this function
    let lea_of = |r: Register| -> Option<u64> {
        let mut found = None;
        for (&ip, i) in insns.range(..load.ip()).rev() {
            let _ = ip;
            if i.mnemonic() == Mnemonic::Lea && i.op0_register().full_register() == r && i.is_ip_rel_memory_operand() {
                found = Some(i.ip_rel_memory_address());
                break;
            }
        }
        found.or_else(|| insns.values().find(|i| i.mnemonic() == Mnemonic::Lea && i.op0_register().full_register() == r && i.is_ip_rel_memory_operand()).map(|i| i.ip_rel_memory_address()))
    };
    let base = if nth == 0 { lea_of(base_reg)? } else {
        // the nth `lea base,[rip+X]` of the function: those before the load, closest first, then the others
        let mut all: Vec<u64> = insns.range(..load.ip()).rev().map(|(_, i)| i).chain(insns.range(load.ip()..).map(|(_, i)| i))
            .filter(|i| i.mnemonic() == Mnemonic::Lea && i.op0_register().full_register() == base_reg && i.is_ip_rel_memory_operand())
            .map(|i| i.ip_rel_memory_address()).collect();
        all.dedup();
        *all.get(nth)?
    };
    let (table, rebase) = if img.is_base(base) {
        (base + load.memory_displacement64(), base) // RVAs, rebased by the image base
    } else {
        (base.wrapping_add(load.memory_displacement64()), if add_base == Some(base_reg) { base } else { add_base.and_then(lea_of).unwrap_or(base) })
    };
    // the index computed from a compared register by non-decreasing steps (MSVC's memset / memcpy:
    // `cmp R8,0x80; jae loop; lea R9,[R8+0xF]; and R9,-16; mov R11,R9; shr R11,4; mov R11D,[R10+R11*4+rva]`):
    // the compared maximum carried forward to the load. Tried first: it follows the value live at the load,
    // where the backward search below can pick a compare of an older value of the same register.
    let sim_at = |at: u64, index: Register| -> Option<u64> {
        let fwd: Vec<&Instruction> = prev.iter().rev().copied().collect(); // in program order, up to the jump
        let at_load = fwd.iter().position(|i| i.ip() == at)?;
        for c in (0..at_load).rev() {
            let i = fwd[c];
            if i.mnemonic() != Mnemonic::Cmp || i.op_kind(0) != OpKind::Register || !is_imm(i.op_kind(1)) || c + 1 >= at_load { continue; }
            // the values the code after the branch sees, lo..=hi at the register's width: `ja` / `jae` leave the low
            // ones; `jbe` / `jb` the high ones (Rust's `lea eax,[rsi-8]; cmp eax,-8; jbe default; dec esi`: 1..=7)
            let width = |r: Register| -> u64 { if r.size() >= 8 { u64::MAX } else { (1u64 << (8 * r.size() as u64)) - 1 } };
            let cw = width(i.op0_register());
            let imm = i.immediate(1) & cw;
            // (the instructions here are in address order, not a path: the branch is taken on the way to the load
            // when its target lies between it and the load; then `ja` / `jae` would leave the high values, which no
            // table needs, so only the fall-through after `jbe` / `jb` gives the high ones)
            let br = fwd[c + 1];
            let taken = is_near(br) && br.near_branch_target() > br.ip() && br.near_branch_target() <= at;
            let range = match (br.mnemonic(), taken) {
                (Mnemonic::Jae | Mnemonic::Jb, _) if imm == 0 => continue,
                (Mnemonic::Jae, _) | (Mnemonic::Jb, true) => (0, imm - 1),
                (Mnemonic::Ja, _) | (Mnemonic::Jbe, true) => (0, imm),
                (Mnemonic::Jbe, false) => if imm == cw { continue } else { (imm + 1, cw) },
                (Mnemonic::Jb, false) => (imm, cw),
                _ => continue,
            };
            let mut vals: std::collections::HashMap<Register, (u64, u64)> = std::collections::HashMap::new();
            // the index may be computed from the compared register before the compare (GCC, harfbuzz's
            // `mov eax,ebx; shr eax,8; cmp ebx,0x20ff; ja default; ... movsxd rax,[rdx+rax*4]`): the steps from the
            // last write of that register (a few plain instructions back), the compared range holding all along
            let creg = i.op0_register().full_register();
            let mut s = c;
            while s > 0 && c - s < 12 {
                let j = fwd[s - 1];
                let plain = j.flow_control() == FlowControl::ConditionalBranch || (j.flow_control() == FlowControl::Next && matches!(j.mnemonic(),
                    Mnemonic::Mov | Mnemonic::Movzx | Mnemonic::Movsx | Mnemonic::Movsxd | Mnemonic::Lea | Mnemonic::And | Mnemonic::Shr | Mnemonic::Shl
                    | Mnemonic::Sar | Mnemonic::Add | Mnemonic::Sub | Mnemonic::Or | Mnemonic::Xor | Mnemonic::Cmp | Mnemonic::Test | Mnemonic::Inc | Mnemonic::Dec));
                let writes = j.flow_control() == FlowControl::Next && j.op_count() > 0 && j.op_kind(0) == OpKind::Register
                    && j.op0_register().full_register() == creg && !matches!(j.mnemonic(), Mnemonic::Cmp | Mnemonic::Test);
                // (a branch into the window from elsewhere, or over part of it, would bring other values: it ends here)
                let into = |lo: u64, hi: u64| insns.values().any(|b| matches!(b.flow_control(), FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch) && is_near(b) && b.near_branch_target() > lo && b.near_branch_target() <= hi);
                let over = j.flow_control() == FlowControl::ConditionalBranch && is_near(j) && j.near_branch_target() > j.ip() && j.near_branch_target() <= at;
                if !plain || writes || over || into(j.ip(), fwd[c].ip()) {
                    // the compared register written as another plus a constant (`lea eax,[rsi-8]`, `mov eax,esi`): that
                    // one's range too, at the same width, if nothing between writes it and no branch comes in
                    if writes && !into(j.ip(), fwd[c].ip()) && matches!(j.mnemonic(), Mnemonic::Lea | Mnemonic::Mov) {
                        let (b, d) = if j.mnemonic() == Mnemonic::Lea && j.memory_index() == Register::None && j.memory_base() != Register::RIP { (j.memory_base().full_register(), j.memory_displacement64()) }
                            else if j.mnemonic() == Mnemonic::Mov && j.op_kind(1) == OpKind::Register { (j.op_register(1).full_register(), 0) } else { (Register::None, 0) };
                        let kept = b != Register::None && b != creg && !fwd[s..c].iter().any(|w| w.op_count() > 0 && w.op_kind(0) == OpKind::Register && w.op0_register().full_register() == b && !matches!(w.mnemonic(), Mnemonic::Cmp | Mnemonic::Test));
                        let (lo, hi) = (range.0.wrapping_sub(d) & cw, range.1.wrapping_sub(d) & cw);
                        if kept && lo <= hi { vals.insert(b, (lo, hi)); }
                    }
                    break;
                }
                s -= 1;
            }
            vals.insert(creg, range);
            for (k, j) in fwd[s..at_load].iter().enumerate() {
                if s + k == c || s + k == c + 1 { continue; }   // (the compare and its branch)
                if j.op_count() == 0 || j.op_kind(0) != OpKind::Register || matches!(j.mnemonic(), Mnemonic::Cmp | Mnemonic::Test) { continue; }
                let d = j.op0_register().full_register();
                let w = width(j.op0_register());
                let src = |n: u32| if j.op_kind(n) == OpKind::Register { vals.get(&j.op_register(n).full_register()).copied() } else { None };
                // (a step that wraps at the width leaves no range)
                let add = |r: (u64, u64), x: u64| { let (lo, hi) = (r.0.wrapping_add(x) & w, r.1.wrapping_add(x) & w); if lo <= hi && hi.wrapping_sub(lo) == r.1 - r.0 { Some((lo, hi)) } else { None } };
                let v = match j.mnemonic() {
                    Mnemonic::Mov | Mnemonic::Movzx | Mnemonic::Movsxd => src(1).filter(|r| r.1 <= w),
                    Mnemonic::Lea if j.memory_index() == Register::None => vals.get(&j.memory_base().full_register()).and_then(|&b| add(b, j.memory_displacement64())),
                    Mnemonic::And if is_imm(j.op_kind(1)) => vals.get(&d).map(|x| (0, x.1.min(j.immediate(1) & w))),
                    Mnemonic::Shr if is_imm(j.op_kind(1)) => vals.get(&d).map(|x| (x.0 >> (j.immediate(1) & 63), x.1 >> (j.immediate(1) & 63))),
                    Mnemonic::Add if is_imm(j.op_kind(1)) => vals.get(&d).and_then(|&x| add(x, j.immediate(1))),
                    Mnemonic::Sub if is_imm(j.op_kind(1)) => vals.get(&d).and_then(|&x| add(x, j.immediate(1).wrapping_neg())),
                    Mnemonic::Inc => vals.get(&d).and_then(|&x| add(x, 1)),
                    Mnemonic::Dec => vals.get(&d).and_then(|&x| add(x, w)),
                    _ => None,
                };
                match v { Some(v) => { vals.insert(d, v); } None => { vals.remove(&d); } }
            }
            return vals.get(&index).map(|r| r.1).filter(|&v| v < 4096).map(|v| v + 1);
        }
        None
    };
    // MSVC's two-level switch: the index is a byte of an index table, `movzx I,byte [B+J+rva]` with the same image
    // base (`cmp J,N; ja default; movsxd J; movzx eax,[rdx+rax+itab]; mov ecx,[rdx+rax*4+tab]; add rcx,rdx; jmp rcx`):
    // the table has as many entries as the largest byte among the index table's J+1 says. Tried first: a compare
    // found for I itself would be J's, the index table's length. Variants: the base as the address's index (`movzx
    // eax,byte [rax+r13+itab]`), a table of words (`movzx eax,word [B+J*2+itab]`), the index table's address in
    // another register (a `lea` of it, or of the image base again)
    let mut bound = None;
    if img.is_base(base) {
        let def = prev.iter().filter(|i| i.ip() < load.ip()).find(|i| i.op_count() >= 1 && i.op_kind(0) == OpKind::Register && i.op0_register().full_register() == index);
        let m = def.filter(|m| m.mnemonic() == Mnemonic::Movzx && m.op_kind(1) == OpKind::Memory && m.memory_index() != Register::None && m.memory_base() != Register::None
            && m.memory_base() != Register::RIP && matches!((m.memory_size(), m.memory_index_scale()), (iced_x86::MemorySize::UInt8, 1) | (iced_x86::MemorySize::UInt16, 2)));
        // the index table's register T and the index J: T the image base's register, or one a `lea` sets
        let value = |r: Register| if r == base_reg { Some(base) } else { lea_of(r) };
        let tj = m.and_then(|m| {
            let (b, x) = (m.memory_base().full_register(), m.memory_index().full_register());
            if m.memory_index_scale() == 2 { return value(b).map(|v| (v, x)); }
            if b == base_reg || x == base_reg { return Some((base, if b == base_reg { x } else { b })); }
            value(b).map(|v| (v, x)).or_else(|| value(x).map(|v| (v, b)))
        });
        if let (Some(m), Some((tv, j))) = (m, tj) {
            let word = m.memory_index_scale() == 2;
            // (a bound past 64 Ki is no index table's but a compare of another value, found on another path: in
            // d3dcompiler_47 up to 0x270f0004, and the table read a byte at a time took the lift past 15 minutes)
            // (the one path to it first: every compare on the way bounds J, the tightest wins; d3dcompiler_47's
            // binary search at 0x1b429 compares J with 0x151 and its copy with 0xd4, and its switch at 0x40d3e is
            // reached by `cmp eax,0x8a; jbe` from 0x40a8c, where a compare above it in address order said 1. Then
            // the compares before it in address order, as before; then its own block's, and a branch's into it)
            let own = |m: &Instruction| {
                let blk: Vec<&Instruction> = prev_block.iter().copied().filter(|i| i.ip() <= m.ip()).collect();
                if blk.iter().any(|i| i.ip() == m.ip()) { table_bound(&blk, m.ip(), j) } else { None }
            };
            let nj = path_bound(insns, m, j).or_else(|| sim_at(m.ip(), j)).or_else(|| table_bound(&prev, m.ip(), j))
                .or_else(|| own(m)).or_else(|| table_bound_by_jump(insns, m, j, chunk));
            if dbg { eprintln!("  index table's bound: path {:?} own {:?} by jump {:?} sim {:?} order {:?}", path_bound(insns, m, j), own(m), table_bound_by_jump(insns, m, j, chunk), sim_at(m.ip(), j), table_bound(&prev, m.ip(), j)); }
            if let Some(nj) = nj.filter(|&n| n <= 1 << 16) {
                let itab = tv.wrapping_add(m.memory_displacement64());
                let max = (0..nj).filter_map(|k| if word { img.bytes(itab + 2 * k).filter(|b| b.len() >= 2).map(|b| u64::from(u16::from_le_bytes([b[0], b[1]]))) } else { img.u8(itab + k).map(u64::from) }).max();
                if let Some(mx) = max { bound = Some(mx + 1); }
            }
            if dbg { eprintln!("  index table: J {j:?}, bound {bound:?}"); }
        }
    }
    // an index that cannot be larger, whatever compares say (ART's verifier: `lea -0x80(%rbx),%eax; movzbl %al,%eax`,
    // 256 opcodes, where a compare found on another path said 14): taken first, its table read while it is code
    let provable: Option<u64> = {
        let d = prev_block.iter().filter(|i| i.ip() < load.ip()).find(|i| i.op_count() >= 1 && i.op_kind(0) == OpKind::Register && i.op0_register().full_register() == index);
        d.and_then(|d| match d.mnemonic() {
            Mnemonic::Movzx if d.op_kind(1) == OpKind::Register && d.op_register(1).size() == 1 => Some(256),
            Mnemonic::Movzx if d.op_kind(1) == OpKind::Memory && d.memory_size() == iced_x86::MemorySize::UInt8 => Some(256),
            Mnemonic::And if is_imm(d.op_kind(1)) && d.immediate(1) < 4096 => Some(d.immediate(1) + 1),
            _ => None,
        })
    };
    // (the block's own compare first; then a provable bound; those before an unconditional jump above the block only
    // when nothing else says)
    let in_block = prev_block.iter().any(|i| i.ip() == load.ip());
    if dbg { eprintln!("  bounds: index table {bound:?} block {:?} provable {provable:?} by branch {:?} sim {:?} order {:?} guard {:?}", if in_block { table_bound(&prev_block, load.ip(), index) } else { None },
        table_bound_by_branch(insns, &load, index), sim_at(load.ip(), index), table_bound(&prev, load.ip(), index), guard_bound(&prev, load.ip())); }
    let bound = bound.or_else(|| if chunk { path_bound(insns, &load, index) } else { None });
    let bound = bound.or_else(|| if in_block { table_bound(&prev_block, load.ip(), index) } else { None }).or(provable).or_else(|| table_bound_by_jump(insns, &load, index, chunk))
        .or_else(|| sim_at(load.ip(), index)).or_else(|| table_bound(&prev, load.ip(), index))
        .or_else(|| guard_bound(&prev, load.ip())).or_else(|| path_bound(insns, &load, index));
    // an index that is a bit's number (`bsf` of a mask, bionic's string functions): at most the register's width,
    // and the table may be shorter (its entries up to the first that is not code)
    let by_provable = provable.is_some_and(|p| bound == Some(p));
    let bit_index = bound.is_none() && prev.iter().filter(|i| i.ip() < load.ip())
        .find(|i| i.op_count() >= 1 && i.op_kind(0) == OpKind::Register && i.op0_register().full_register() == index)
        .is_some_and(|d| matches!(d.mnemonic(), Mnemonic::Bsf | Mnemonic::Tzcnt | Mnemonic::Bsr | Mnemonic::Lzcnt));
    let bound = if bit_index { Some(64) } else { bound };
    let bit_index = bit_index || by_provable;
    // the index's largest value followed back through `shr`, `and` and a zero-extending byte or word load
    // (unwindstack's DWARF opcodes: `movzbl; shr $6`), when nothing above bounded it
    let bound = bound.or(provable).or_else(|| {
        fn max_of(prev: &[&Instruction], before: u64, r: Register, depth: u32) -> Option<u64> {
            if depth > 6 { return None; }
            let d = prev.iter().filter(|i| i.ip() < before).find(|i| i.op_count() >= 1 && i.op_kind(0) == OpKind::Register && i.op0_register().full_register() == r)?;
            match d.mnemonic() {
                Mnemonic::Shr if is_imm(d.op_kind(1)) => max_of(prev, d.ip(), r, depth + 1).map(|m| m >> (d.immediate(1) & 63)),
                Mnemonic::And if is_imm(d.op_kind(1)) => Some(d.immediate(1) & 0xFFFF_FFFF),
                Mnemonic::Movzx if d.op_kind(1) == OpKind::Memory => Some(if d.memory_size() == iced_x86::MemorySize::UInt8 { 255 } else { 65535 }),
                Mnemonic::Movzx => Some(if d.op_register(1).size() == 1 { 255 } else { 65535 }),
                Mnemonic::Mov if d.op_kind(1) == OpKind::Register => max_of(prev, d.ip(), d.op_register(1).full_register(), depth + 1),
                _ => None,
            }
        }
        max_of(&prev, load.ip(), index, 0).filter(|&m| m < 4096).map(|m| m + 1)
    });
    // still none, a table of offsets from itself (`lea T; movslq (T,I,4); add T`): its entries up to the first that is
    // not code (hand-written memcmp's tail, indexed by what a loop left over)
    let self_rel = load.mnemonic() == Mnemonic::Movsxd && rebase == table;
    let soft = bound.is_none() && self_rel;
    let bit_index = bit_index || soft;
    let bound = if soft { Some(256) } else { bound };
    // a table of offsets from itself that several jumps share (bionic's memcmp: 80 entries, its jumps bounded by
    // their own compares at 2 or 32): its entries past the bound too, while they stay in this function
    let extend = self_rel && range.is_some();
    if bound.is_none() && std::env::var_os("LIFTER_DEBUG").is_some() { eprintln!("table without bound: jmp at 0x{:x}, load at 0x{:x}", jmp.ip(), load.ip()); }
    if dbg { eprintln!("  base 0x{base:x} table 0x{table:x} bound {bound:?} range {range:x?}"); }
    // A table with no bound (Rust's match on an enum's tag, whose range only its type says: `sub rcx,2; cmovb
    // rcx,16; movsxd rcx,[r15+rcx*4]`): its entries read while they land in the function (from its entry to the
    // next), up to where another object the code names starts (tables follow one another: the next one's entries,
    // taken against this base, would land inside the function too). Without the function's end, not trusted.
    let unbounded = bound.is_none();
    let (lo, hi) = match (unbounded, range) { (false, _) => (0, u64::MAX), (true, Some(r)) => r, (true, None) => return None };
    // (a bound found among the instructions before the load may be another compare's: no table reads past the next
    // object either, where Rust's next table starts with entries that land in code too)
    let next_obj = data_refs(img).range(table + 1..).next().copied().unwrap_or(u64::MAX);
    // (and, read with no bound, only where an instruction starts in a sweep of the function: an entry of the next
    // table taken against this base lands mid-instruction, and decoding there split libglycin's real code)
    let starts: Option<BTreeSet<u64>> = unbounded.then(|| {
        let mut set = BTreeSet::new();
        if let Some(b) = img.bytes(lo) {
            let b = &b[..b.len().min(hi.saturating_sub(lo).min(1 << 20) as usize)];
            let mut d = Decoder::with_ip(img.bits, b, lo, DecoderOptions::NONE);
            let mut i = Instruction::default();
            while d.can_decode() { d.decode_out(&mut i); if i.is_invalid() { break; } set.insert(i.ip()); }
        }
        set
    });
    // a target may be in another part of the function (GCC's .cold): any code will do
    let inside = |t: u64| img.is_code(t) && t >= lo && t < hi && starts.as_ref().map_or(true, |s| s.contains(&t));
    let mut out = Vec::new();
    let in_func = |t: u64| range.is_some_and(|(a, b)| t >= a && t < b);
    // A bound the index's type gives (a byte: 256) is only how far the table may go, read while its entries are code.
    // Past the table's real end the next tables' entries, taken against this base, land in other functions, some
    // mid-instruction (busybox's cmdtxt: 81 entries read for about 25, one inside a `cmp` of expand_one_var, decoded
    // as a far jump). Such a read stops at the first entry outside the function or not where an instruction starts
    // in a sweep of it.
    let spec_starts: Option<BTreeSet<u64>> = (bit_index && !unbounded).then_some(range).flatten().map(|(a, b)| {
        let mut set = BTreeSet::new();
        if let Some(by) = img.bytes(a) {
            let by = &by[..by.len().min(b.saturating_sub(a).min(1 << 20) as usize)];
            let mut d = Decoder::with_ip(img.bits, by, a, DecoderOptions::NONE);
            let mut i = Instruction::default();
            while d.can_decode() { d.decode_out(&mut i); if i.is_invalid() { break; } set.insert(i.ip()); }
        }
        set
    });
    let limit = if extend { bound.unwrap_or(0).max(256) } else { bound.unwrap_or(1024) };
    for k in 0..limit.min(4096) {
        let width = if load.memory_index_scale() == 8 { 8 } else { 4 };
        if table + k * width >= next_obj { break; }
        if extend && k >= bound.unwrap_or(0) {
            let Some(e) = img.u32(table + k * 4) else { break };
            let t = rebase.wrapping_add(e as i32 as i64 as u64);
            if !in_func(t) || !inside(t) { break; }
            out.push(t);
            continue;
        }
        let t = if load.memory_index_scale() == 8 {
            let Some(b) = img.bytes(table + k * 8) else { break };
            if b.len() < 8 { break; }
            u64::from_le_bytes(b[..8].try_into().unwrap())   // (absolute: the image's relocations applied)
        } else {
            let Some(e) = img.u32(table + k * 4) else { break };
            if load.mnemonic() == Mnemonic::Movsxd { rebase.wrapping_add(e as i32 as i64 as u64) } else { rebase.wrapping_add(u64::from(e)) }
        };
        if out.len() >= 2 && spec_starts.as_ref().is_some_and(|s| !in_func(t) || !s.contains(&t)) { break; }
        if !inside(t) {
            // a table of absolute addresses bounded by a mask (`and eax,0x7f`) may be shorter than the mask says
            // (Lua's 83 opcodes in 128): its entries up to the first that is not code
            if load.memory_index_scale() == 8 && out.len() >= 2 { break; }
            if bit_index && out.len() >= 2 { break; }
            if dbg { eprintln!("  entry {k}: 0x{t:x} is no code of the function: no table"); }
            if bound.is_some() { return None; }
            break;
        }
        out.push(t);
    }
    if unbounded && out.len() < 2 { return None; }
    if unbounded && std::env::var_os("LIFTER_DEBUG").is_some() { eprintln!("table read without bound: jmp at 0x{:x}, table 0x{table:x}, function 0x{lo:x}..0x{hi:x}: {:x?}", jmp.ip(), out); }
    let sure = !unbounded && !bit_index;
    if sure && !out.is_empty() && !img.elf { bounded_tables(|m| m.insert(jmp.ip(), out.clone())); }
    (!out.is_empty()).then_some((out, sure))
}

/// Where a value is while it is followed backwards through a function (registers as full registers).
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
enum Loc {
    Reg(Register),
    Mem(Register, Register, u32, u64), // base, index, scale, displacement
}
fn loc_of(i: &Instruction, n: u32) -> Option<Loc> {
    match i.op_kind(n) {
        OpKind::Register if i.op_register(n).is_gpr() => Some(Loc::Reg(i.op_register(n).full_register())),
        OpKind::Memory if i.segment_prefix() == Register::None => Some(Loc::Mem(i.memory_base(), i.memory_index(), i.memory_index_scale(), i.memory_displacement64())),
        _ => None,
    }
}
/// The most values an index may take for its table to be read.
const MAX_VALUES: usize = 4096;
type Pending = Vec<(Loc, BTreeSet<i64>)>;

/// 32-bit code: the values a register can hold at an indirect jump, found by walking the function backwards
/// along its control flow: `and I,mask`, `cmp I,N` + `ja` / `jb`, `sub I,N` + `jb` (the hand-written memcpy
/// indexes its tables with -N..-1), copies, constants, and index tables (`movzx I, byte ptr [J+table]`).
/// A way in that says nothing is left out: the jump keeps its run-time path (`rt_call`) for what was missed.
struct Values<'a> {
    img: &'a Image,
    f: &'a Func,
    sources: &'a BTreeMap<u64, Vec<u64>>, // a branch target -> the branches and table jumps that go there
    info: InstructionInfoFactory,
    budget: u32,
    seen: BTreeSet<(u64, Loc)>,
    data: Vec<(u64, u64)>, // index tables read on the way
}

impl Values<'_> {
    fn written(&mut self, i: &Instruction) -> Vec<Register> {
        self.info.info(i).used_registers().iter().filter(|u| matches!(u.access(), OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite)).map(|u| u.register().full_register()).collect()
    }
    /// The values of `loc` just before the instruction at `ip` runs. `pend`: what later compares say about other places.
    fn before(&mut self, ip: u64, loc: Loc, pend: &Pending, depth: u32) -> Option<BTreeSet<i64>> {
        if let Some((_, s)) = pend.iter().find(|(l, _)| *l == loc) {
            return Some(s.clone());
        }
        if depth > 12 || self.budget == 0 || !self.seen.insert((ip, loc)) {
            return None;
        }
        let f = self.f;
        let mut edges: Vec<(u64, bool)> = Vec::new();
        if let Some((&p, i)) = f.insns.range(..ip).next_back() {
            if i.next_ip() == ip && matches!(i.flow_control(), FlowControl::Next | FlowControl::Call | FlowControl::IndirectCall | FlowControl::ConditionalBranch) {
                edges.push((p, false));
            }
        }
        if let Some(v) = self.sources.get(&ip) {
            edges.extend(v.iter().map(|&p| (p, true)));
        }
        let fork = u32::from(edges.len() > 1);
        let mut out = BTreeSet::new();
        let mut any = false;
        for (p, taken) in edges {
            if let Some(v) = self.after(p, taken, loc, pend, depth + fork) {
                out.extend(v);
                any = true;
            }
        }
        (any && out.len() <= MAX_VALUES).then_some(out)
    }
    /// The values of `loc` once the instruction at `p` ran and control went on (`taken`: along its branch).
    fn after(&mut self, p: u64, taken: bool, loc: Loc, pend: &Pending, depth: u32) -> Option<BTreeSet<i64>> {
        if self.budget == 0 {
            return None;
        }
        self.budget -= 1;
        let f = self.f;
        let i = &f.insns[&p];
        match i.flow_control() {
            FlowControl::ConditionalBranch => {
                let mut pend = pend.clone();
                if let Some((x, set)) = self.branch_says(i, taken) {
                    if x == loc {
                        return Some(set);
                    }
                    pend.push((x, set));
                }
                self.before(p, loc, &pend, depth)
            }
            FlowControl::UnconditionalBranch | FlowControl::IndirectBranch => self.before(p, loc, pend, depth),
            FlowControl::Call if is_near(i) && i.near_branch_target() == i.next_ip() => {
                // `call $+5` only pushes the address after it: position-independent code learns where it is so
                let top = Loc::Mem(Register::ESP, Register::None, 1, 0);
                if loc == top {
                    return Some([i.next_ip() as i64].into());
                }
                let back = |l: Loc| match l {
                    Loc::Mem(Register::ESP, x, sc, d) => Loc::Mem(Register::ESP, x, sc, u64::from((d as u32).wrapping_sub(4))),
                    l => l,
                };
                let pend: Pending = pend.iter().filter(|(l, _)| *l != top).map(|(l, s)| (back(*l), s.clone())).collect();
                self.before(p, back(loc), &pend, depth)
            }
            FlowControl::Call | FlowControl::IndirectCall => {
                // a call keeps EBX, ESI, EDI, EBP and (we assume) memory that is not addressed from ESP
                let lost = |l: &Loc| matches!(l, Loc::Reg(Register::RAX | Register::RCX | Register::RDX) | Loc::Mem(Register::ESP, ..));
                if lost(&loc) {
                    return None;
                }
                let pend: Pending = pend.iter().filter(|(l, _)| !lost(l)).cloned().collect();
                self.before(p, loc, &pend, depth)
            }
            FlowControl::Next => self.step(i, loc, pend, depth),
            _ => None,
        }
    }
    /// What the conditional branch `i` says on one of its edges: `cmp X,N` + below -> X in 0..N-1;
    /// `sub X,N` + below (a borrow) -> X in -N..-1.
    fn branch_says(&mut self, i: &Instruction, taken: bool) -> Option<(Loc, BTreeSet<i64>)> {
        use ConditionCode as C;
        let or_equal = match (i.condition_code(), taken) {
            (C::b, true) | (C::ae, false) => false,
            (C::be, true) | (C::a, false) => true,
            _ => return None,
        };
        // the instruction that set the flags: the closest one before the branch, across moves
        let f = self.f;
        let mut at = i.ip();
        let mut between: Vec<Register> = Vec::new();
        for _ in 0..32 {
            let (&q, qi) = f.insns.range(..at).next_back()?;
            if qi.next_ip() != at || qi.flow_control() != FlowControl::Next || self.sources.contains_key(&at) {
                return None;
            }
            if arith_flags_modified(qi) {
                let x = loc_of(qi, 0)?;
                if opsize(qi, 0) != 4 || qi.op_count() != 2 {
                    return None;
                }
                let touched = match x {
                    Loc::Reg(r) => between.contains(&r),
                    Loc::Mem(b, ix, _, _) => (b != Register::None && between.contains(&b.full_register())) || (ix != Register::None && between.contains(&ix.full_register())),
                };
                // the bound: an immediate, or a register that holds a constant (`mov edi,7 ... cmp eax,edi`; `push 15; pop ecx`)
                let bound = if is_imm(qi.op_kind(1)) {
                    i64::from(qi.immediate(1) as u32)
                } else if qi.mnemonic() == Mnemonic::Cmp && qi.op_kind(1) == OpKind::Register && qi.op_register(1).size() == 4 {
                    let v = self.before(q, Loc::Reg(qi.op_register(1).full_register()), &Vec::new(), 8)?;
                    if v.len() != 1 {
                        return None;
                    }
                    *v.first()?
                } else {
                    return None;
                };
                let n = bound + i64::from(or_equal);
                if touched || !(0..=MAX_VALUES as i64).contains(&n) {
                    return None;
                }
                return match qi.mnemonic() {
                    Mnemonic::Cmp => Some((x, (0..n).collect())),
                    Mnemonic::Sub => Some((x, (0..n).map(|v| v - bound).collect())),
                    _ => None,
                };
            }
            between.extend(self.written(qi));
            at = q;
        }
        None
    }
    /// Backwards across a plain instruction: it leaves the value alone, copies it, or computes it.
    fn step(&mut self, i: &Instruction, loc: Loc, pend: &Pending, depth: u32) -> Option<BTreeSet<i64>> {
        use Mnemonic as M;
        let (ip, m) = (i.ip(), i.mnemonic());
        let w = self.written(i);
        let acc0 = self.info.info(i).op0_access();
        let writes0 = i.op_count() > 0 && matches!(acc0, OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite);
        let imm1 = i.op_count() == 2 && is_imm(i.op_kind(1));
        // places addressed from ESP move when ESP does
        let sp: Option<i64> = if matches!(m, M::Add | M::Sub) && i.op_kind(0) == OpKind::Register && i.op0_register() == Register::ESP && imm1 {
            let n = i64::from(i.immediate(1) as u32 as i32);
            Some(if m == M::Add { n } else { -n })
        } else if i.stack_pointer_increment() != 0 {
            Some(i64::from(i.stack_pointer_increment()))
        } else if w.contains(&Register::RSP) {
            None
        } else {
            Some(0)
        };
        let wide = |n: u32| match i.op_kind(n) {
            OpKind::Register => i.op_register(n).size() == 4,
            OpKind::Memory => i.memory_size().size() == 4,
            _ => false,
        };
        let dst = if i.op_count() > 0 { loc_of(i, 0) } else { None };
        let copy: Option<(Loc, Loc)> = if m == M::Mov && i.op_count() == 2 && wide(0) && wide(1) { loc_of(i, 0).zip(loc_of(i, 1)) } else { None };
        // a place named after the instruction, as the place that held its value before; None: the instruction made the value
        let top = Loc::Mem(Register::ESP, Register::None, 1, 0);
        let carry = |l: Loc| -> Option<Loc> {
            if let Some((x, y)) = copy {
                if l == x {
                    return Some(y);
                }
            }
            if m == M::Push && l == top {
                return if i.op_kind(0) == OpKind::Register && i.op0_register().size() == 4 { Some(Loc::Reg(i.op0_register().full_register())) } else { None };
            }
            if m == M::Pop && i.op_kind(0) == OpKind::Register && i.op0_register().size() == 4 && l == Loc::Reg(i.op0_register().full_register()) {
                return Some(top); // what was on top of the stack
            }
            match l {
                Loc::Reg(r) => (!w.contains(&r)).then_some(l),
                Loc::Mem(b, x, sc, d) => {
                    if (writes0 && dst == Some(l)) || (x != Register::None && w.contains(&x.full_register())) {
                        None
                    } else if b == Register::ESP {
                        sp.map(|delta| Loc::Mem(b, x, sc, u64::from((d as u32).wrapping_add(delta as u32))))
                    } else {
                        (b == Register::None || !w.contains(&b.full_register())).then_some(l)
                    }
                }
            }
        };
        let pend: Pending = pend.iter().filter_map(|(l, s)| carry(*l).map(|l| (l, s.clone()))).collect();
        if let Some(l) = carry(loc) {
            return self.before(ip, l, &pend, depth);
        }
        let Loc::Reg(r) = loc else {
            if m == M::Push && loc == top && is_imm(i.op_kind(0)) {
                return Some([i64::from(i.immediate(0) as u32)].into());
            }
            return (m == M::Mov && dst == Some(loc) && imm1 && wide(0)).then(|| [i64::from(i.immediate(1) as u32)].into());
        };
        if !(i.op_count() > 0 && i.op_kind(0) == OpKind::Register && i.op0_register().full_register() == r) {
            return None; // written on the side (pop, xchg, mul, ...)
        }
        let full = wide(0);
        let n = if imm1 { i.immediate(1) as u32 } else { 0 };
        let same = i.op_count() == 2 && i.op_kind(1) == OpKind::Register && i.op_register(1) == i.op0_register();
        let map = |s: BTreeSet<i64>, g: &dyn Fn(i64) -> i64| -> BTreeSet<i64> { s.into_iter().map(g).collect() };
        match m {
            M::Mov if full && imm1 => Some([i64::from(n)].into()),
            M::Xor | M::Sub if full && same => Some([0].into()),
            M::And if full && imm1 && (n as usize) < MAX_VALUES => Some((0..=i64::from(n)).collect()),
            M::And if full && i.op_kind(1) == OpKind::Register => {
                let s = self.before(ip, loc, &pend, depth)?;
                (*s.first()? >= 0).then(|| (0..=*s.last().unwrap()).collect())
            }
            // an index table: `movzx I, byte ptr [J+table]`, or `mov I8, [J+table]` into a register that was cleared
            M::Movzx | M::Mov if i.op_kind(1) == OpKind::Memory && i.memory_size().size() == 1 && (full || (m == M::Mov && i.op0_register().size() == 1 && !high8(i.op0_register()))) => {
                let (b, x, table) = (i.memory_base(), i.memory_index(), i.memory_displacement64());
                let j = if x == Register::None { b } else if b == Register::None && i.memory_index_scale() == 1 { x } else { Register::None };
                if j == Register::None || j.size() != 4 || self.img.bytes(table).is_none() || i.segment_prefix() != Register::None {
                    return (m == M::Movzx).then(|| (0..=255).collect());
                }
                let s = self.before(ip, Loc::Reg(j.full_register()), &pend, depth)?;
                if m == M::Mov {
                    // the rest of the register must be clear (`xor I,I` before, or I is the small index itself)
                    let rest = if j.full_register() == r { s.clone() } else { self.before(ip, loc, &pend, depth)? };
                    if !rest.iter().all(|v| (0..=255).contains(v)) {
                        return None;
                    }
                }
                let mut out = BTreeSet::new();
                for v in &s {
                    out.insert(i64::from(*self.img.bytes((table as i64 + v) as u64 & 0xFFFF_FFFF)?.first()?));
                }
                let (lo, hi) = (*s.first()?, *s.last()?);
                self.data.push(((table as i64 + lo) as u64, (table as i64 + hi + 1) as u64));
                Some(out)
            }
            M::Movzx if full && opsize(i, 1) == 1 => Some((0..=255).collect()),
            // a position-independent table (LLVM): `call $+5; pop R ... add R,[I*4+table]; jmp R`, where the table
            // holds each target's distance from the address R was loaded with
            M::Add if full && i.op_kind(1) == OpKind::Memory && i.memory_size().size() == 4 && i.memory_base() == Register::None && i.memory_index() != Register::None && i.memory_index_scale() == 4 && i.segment_prefix() == Register::None => {
                let table = i.memory_displacement64() as i64;
                let bases = self.before(ip, loc, &pend, depth)?;
                let index = self.before(ip, Loc::Reg(i.memory_index().full_register()), &pend, depth)?;
                if bases.len() * index.len() > MAX_VALUES {
                    return None;
                }
                let mut out = BTreeSet::new();
                for &k in &index {
                    let e = self.img.u32((table + 4 * k) as u64 & 0xFFFF_FFFF)?;
                    out.extend(bases.iter().map(|b| (b + i64::from(e as i32)) & 0xFFFF_FFFF));
                }
                self.data.push(((table + 4 * index.first()?) as u64 & 0xFFFF_FFFF, (table + 4 * index.last()? + 4) as u64 & 0xFFFF_FFFF));
                Some(out)
            }
            M::Add | M::Sub if full && imm1 => {
                let d = i64::from(n as i32) * if m == M::Add { 1 } else { -1 };
                Some(map(self.before(ip, loc, &pend, depth)?, &|v| v + d))
            }
            M::Inc | M::Dec if full => {
                let d = if m == M::Inc { 1 } else { -1 };
                Some(map(self.before(ip, loc, &pend, depth)?, &|v| v + d))
            }
            M::Lea if full && i.memory_index() == Register::None && i.memory_base().size() == 4 => {
                let d = i64::from(i.memory_displacement64() as u32 as i32);
                Some(map(self.before(ip, Loc::Reg(i.memory_base().full_register()), &pend, depth)?, &|v| v + d))
            }
            M::Neg if full => Some(map(self.before(ip, loc, &pend, depth)?, &|v| -v)),
            M::Shr | M::Shl if full && imm1 && n < 32 => {
                let s = self.before(ip, loc, &pend, depth)?;
                (*s.first()? >= 0).then(|| map(s, &|v| if m == M::Shr { v >> n } else { v << n }))
            }
            _ => None,
        }
    }
}

/// 32-bit code: the targets of the indirect jumps `pending` of `f`, each with the table bytes read for it.
/// - `jmp dword ptr [I*4+table]`: a table of code addresses (Visual C++ puts it after the function), read for
///   the values the index can take; an entry that is no code address is left out (memcpy's LeadVec-4);
/// - the same behind `movzx I, byte ptr [J+index_table]`: the bound is the index table's;
/// - `jmp reg`: the code addresses the register was loaded with in this function, or the position-independent
///   table LLVM makes (`call $+5; pop R; add R,[I*4+table]; jmp R`).
/// A table whose index has no bound is not trusted and stays an indirect jump.
fn jump_tables32(img: &Image, f: &Func, pending: &[u64]) -> Vec<(u64, Vec<u64>, Vec<(u64, u64)>)> {
    let debug = std::env::var_os("LIFTER_DEBUG").is_some();
    let mut sources: BTreeMap<u64, Vec<u64>> = BTreeMap::new();
    for (&ip, i) in &f.insns {
        if matches!(i.flow_control(), FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch) && is_near(i) {
            sources.entry(i.near_branch_target()).or_default().push(ip);
        }
    }
    for (&ip, ts) in &f.tables {
        for t in ts.iter().collect::<BTreeSet<_>>() {
            sources.entry(*t).or_default().push(ip);
        }
    }
    let mut out = Vec::new();
    for &ip in pending {
        let jmp = &f.insns[&ip];
        let mut v = Values { img, f, sources: &sources, info: InstructionInfoFactory::new(), budget: 3000, seen: BTreeSet::new(), data: Vec::new() };
        let mut targets: Vec<u64> = Vec::new();
        if jmp.op0_kind() == OpKind::Register {
            let Some(s) = v.before(ip, Loc::Reg(jmp.op0_register().full_register()), &Vec::new(), 0) else { continue };
            if !s.iter().all(|&t| t >= 0 && img.is_code(t as u64)) {
                continue;
            }
            targets.extend(s.iter().map(|&t| t as u64));
        } else if is_table_jump(jmp) {
            let table = jmp.memory_displacement64() as i64;
            let index = jmp.memory_index().full_register();
            let set = v.before(ip, Loc::Reg(index), &Vec::new(), 0).or_else(|| {
                // the 64-bit lifter's rule: the closest `cmp I,N` or `and I,mask` before the jump, in address order
                let prev: Vec<&Instruction> = f.insns.range(..=ip).rev().take(65).map(|(_, i)| i).collect();
                let n = table_bound(&prev, ip, index)?;
                if debug { eprintln!("table at 0x{ip:x}: bound {n} by address order"); }
                Some((0..n.min(MAX_VALUES as u64) as i64).collect())
            });
            let Some(set) = set.filter(|s| !s.is_empty()) else {
                if debug { eprintln!("table without bound: jmp at 0x{ip:x}"); }
                continue;
            };
            for &k in &set {
                let at = (table + 4 * k) as u64 & 0xFFFF_FFFF;
                match img.u32(at).map(u64::from).filter(|&t| img.is_code(t)) {
                    Some(t) => targets.push(t),
                    None => if debug { eprintln!("table at 0x{ip:x}: entry {k} (0x{at:x}) is no code address"); },
                }
            }
            v.data.push(((table + 4 * set.first().unwrap()) as u64 & 0xFFFF_FFFF, (table + 4 * set.last().unwrap() + 4) as u64 & 0xFFFF_FFFF));
        } else {
            continue; // through a pointer in memory: a tail call (an import, a virtual method, a function pointer)
        }
        targets.sort();
        targets.dedup();
        if !targets.is_empty() {
            out.push((ip, targets, v.data));
        }
    }
    out
}
/// A machine's task switch: `mov rsp, [mem]` in __switch_to_asm. Each task has a host stack of its own
/// (rt/microvm-x64/run.c): the runtime switches them there.
fn is_switch(img: &Image, i: &Instruction) -> bool {
    img.machine && i.mnemonic() == Mnemonic::Mov && i.op_count() == 2 && i.op_kind(0) == OpKind::Register && i.op0_register() == Register::RSP && i.op_kind(1) == OpKind::Memory
        && img.named.get("__switch_to_asm").is_some_and(|&(a, n)| i.ip() >= a && i.ip() < a + n.max(1))
}
/// `jmp dword ptr [I*4+table]`: the form of a `switch` in 32-bit code.
fn is_table_jump(i: &Instruction) -> bool {
    i.op0_kind() == OpKind::Memory && i.memory_base() == Register::None && i.memory_index() != Register::None && i.memory_index_scale() == 4 && i.segment_prefix() == Register::None
}

/// Decodes the function at `entry` by following its control flow. `entries` are the entries that cut a function:
/// a jump to one of them leaves this function (it becomes a call). Returns the function, the entries it refers
/// to by a call or a jump (hard ones) and, in 32-bit code, the code addresses it holds as immediates (soft ones).
/// An entry with an exception-table entry holds that range; a family's root (or a chunk something named) holds all of
/// the family's ranges, so a jump between its chunks, and a loop across them, stays a `goto` (LF5).
fn decode_func(img: &Image, entry: u64, entries: &BTreeSet<u64>) -> (Func, BTreeSet<u64>, BTreeSet<u64>) {
    let m32 = img.bits == 32;
    // the ranges this function holds: its exception-table entry's, with its family's chunks (LF5); a jump out of them
    // leaves the function. A jump table's own range is the one of them that holds the jump
    let ranges = func_ranges(img, entry);
    let piece = |ip: u64| ranges.as_ref().map(|r| r.iter().copied().find(|&(b, e)| ip >= b && ip < e).unwrap_or(r[0]));
    // what a jump table in a family is read against: the code of its own range, as when each chunk was a function.
    // The code before it in address order may be another chunk's, on no path to it (d3dcompiler_47: a compare there
    // bounded a table at 2 instead of 9, and a `lea` there made two switches share their cases)
    let merged = ranges.as_ref().is_some_and(|r| r.len() > 1);
    fn in_piece(insns: &BTreeMap<u64, Instruction>, piece: Option<(u64, u64)>) -> std::borrow::Cow<'_, BTreeMap<u64, Instruction>> {
        match piece {
            Some((b, e)) => std::borrow::Cow::Owned(insns.range(b..e).map(|(a, i)| (*a, *i)).collect()),
            None => std::borrow::Cow::Borrowed(insns),
        }
    }
    let own_piece = |ip: u64| if merged { piece(ip) } else { None };
    let mut f = Func { insns: BTreeMap::new(), leaders: BTreeSet::new(), tables: BTreeMap::new(), pads: BTreeSet::new(), data: Vec::new(), bad: false, alts: BTreeSet::new(), rets: BTreeSet::new() };
    let mut calls = BTreeSet::new();
    let mut taken = BTreeSet::new();
    let mut refs = BTreeSet::new();
    let mut pending: Vec<u64> = Vec::new(); // 32-bit code: indirect jumps, resolved once what leads to them is decoded
    let mut shared: BTreeMap<u64, Vec<u64>> = BTreeMap::new(); // a table's address -> the jumps through it
    let mut work = vec![entry];
    f.leaders.insert(entry);
    // 64-bit `jmp reg` whose table was not found when it was decoded: what bounds it may be on a path decoded later
    // (zlib's inflate: `cmp eax,0x3f3f; jne A; mov eax,12; jmp B` decoded first, then A: `add eax,-0x3f34; cmp eax,
    // 0x1f; ja default`, falling into B)
    let mut retry: Vec<u64> = Vec::new();
    let outside = |t: u64| (t != entry && entries.contains(&t)) || ranges.as_ref().is_some_and(|r| !r.iter().any(|&(b, e)| t >= b && t < e));
    // a jump table found for the `jmp` at $ip: its targets decoded (or called, outside the function), and the jumps
    // sharing its table given each other's targets
    macro_rules! take_table { ($ip:expr, $ins:expr, $ts:expr) => {{
        let (ip, ins, ts): (u64, Instruction, Vec<u64>) = ($ip, $ins, $ts);
        if ins.op0_kind() == OpKind::Memory { let t = ins.memory_displacement64(); f.data.push((t, t + 8 * ts.len() as u64)); }   // (its slots are no code pointers: lift)
        for &t in &ts {
            if outside(t) {
                calls.insert(t);
            } else {
                f.leaders.insert(t);
                work.push(t);
            }
        }
        // several jumps through one table (bionic's memcmp: 11 jumps, one table of 80, each
        // jump's bound its own compare's): each may go wherever any of them goes
        // (keyed by the table's `lea`: not when that is the image base, which MSVC's tables of offsets all name; every
        // switch of a function would take the others' cases, d3dcompiler_47's one at 0x40d59 four of another's)
        // (in a family, only the code that runs into the jump: a block after a call that does not return may follow
        // another switch's `lea`, d3dcompiler_47's at 0x34bfab)
        let mut at_ = ip;
        let key = f.insns.range(..ip).rev().take(8).take_while(|(&a, i)| { let on = !merged || i.next_ip() == at_; at_ = a; on }).map(|(_, i)| i).find(|i| i.mnemonic() == Mnemonic::Lea && i.is_ip_rel_memory_operand()).map(|i| i.ip_rel_memory_address())
            .filter(|&k| !img.is_base(k));
        let mut ts = ts;
        if let Some(k) = key {
            let sharing: Vec<u64> = shared.get(&k).cloned().unwrap_or_default();
            let mut all: BTreeSet<u64> = ts.iter().copied().collect();
            for j in &sharing { if let Some(o) = f.tables.get(j) { all.extend(o.iter().copied()); } }
            for &t in &all { if !ts.contains(&t) && !outside(t) { f.leaders.insert(t); work.push(t); } }
            ts = all.into_iter().collect();
            for j in &sharing { f.tables.insert(*j, ts.clone()); }
            shared.entry(k).or_default().push(ip);
        }
        f.tables.insert(ip, ts);
    }}; }
    for pad in landing_pads(img, entry) {
        if outside(pad) {
            calls.insert(pad); // in another part of the function (GCC's .cold): an entry of its own
        } else {
            f.leaders.insert(pad);
            work.push(pad);
        }
        f.pads.insert(pad);
    }
    for _round in 0..16 {
        while let Some(start) = work.pop() {
            let mut ip = start;
            loop {
                if f.insns.contains_key(&ip) {
                    break;
                }
                if m32 && !img.is_code(ip) {
                    f.bad = true;
                    break;
                }
                let Some(bytes) = img.bytes(ip) else { f.bad = true; break };
                let mut d = Decoder::with_ip(img.bits, &bytes[..bytes.len().min(16)], ip, DecoderOptions::NONE);
                let ins = d.decode();
                if ins.is_invalid() {
                    f.bad = true;
                    break;
                }
                f.insns.insert(ip, ins);
                if ins.mnemonic() == Mnemonic::Lea && ins.is_ip_rel_memory_operand() && img.is_code(ins.ip_rel_memory_address()) {
                    taken.insert(ins.ip_rel_memory_address());
                }
                // a program that is not position-independent takes a function's address as an immediate too
                // (`mov $f, %eax`: musl's libc_start_main_stage2); with no symbols, that is how it is found
                if !m32 && img.elf && ins.mnemonic() == Mnemonic::Mov && ins.op_count() == 2 && matches!(ins.op_kind(1), OpKind::Immediate32 | OpKind::Immediate32to64 | OpKind::Immediate64) && img.is_code(ins.immediate(1)) {
                    taken.insert(ins.immediate(1));
                }
                // 32-bit code has no RIP-relative `lea`: an address is taken as an immediate (`push offset f`, `mov [x], offset f`)
                if m32 && matches!(ins.mnemonic(), Mnemonic::Push | Mnemonic::Mov) {
                    for n in 0..ins.op_count() {
                        if ins.op_kind(n) == OpKind::Immediate32 && img.is_code(u64::from(ins.immediate32())) {
                            refs.insert(u64::from(ins.immediate32()));
                        }
                    }
                }
                let next = ins.next_ip();
                match ins.flow_control() {
                    FlowControl::Next => {}
                    FlowControl::Call if ins.mnemonic() == Mnemonic::Syscall => {
                        f.leaders.insert(next); f.rets.insert(next); // the runtime's (rt_syscall): it returns here
                        // a machine's program: the kernel restarts a system call a signal interrupted by sending the
                        // program back to the `syscall` itself, after the handler (an address to enter, too)
                        if img.machine { f.leaders.insert(ip); f.rets.insert(ip); }
                    }
                    FlowControl::Call => {
                        if !m32 {
                            calls.insert(ins.near_branch_target());
                        } else if is_near(&ins) && ins.near_branch_target() != next {
                            calls.insert(ins.near_branch_target()); // (`call $+5` only pushes its return address)
                            if is_setjmp_thunk(img, ins.near_branch_target()) { f.pads.insert(next); work.push(next); }   // (a longjmp resumes there)
                        }
                        f.leaders.insert(next);
                        f.rets.insert(next);
                        if !m32 && is_import_thunk(img, ins.near_branch_target(), "_CxxThrowException") { calls.extend(throw_info_functions(img, &f.insns, &ins)); }
                    }
                    FlowControl::IndirectCall => {
                        f.leaders.insert(next);
                        f.rets.insert(next);
                        // 32-bit `call [__imp__setjmp3]`: a longjmp resumes after the call, in this frame (rt/msvcrt.c);
                        // its return address is a landing pad
                        if m32 && ins.op0_kind() == OpKind::Memory && ins.memory_base() == Register::None && ins.memory_index() == Register::None {
                            let slot = ins.memory_displacement64();
                            if is_setjmp_slot(img, slot) {
                                f.pads.insert(next);
                                work.push(next);
                            }
                        }
                        if !m32 && ins.is_ip_rel_memory_operand() && img.imports.iter().any(|(slot, n)| *slot == ins.ip_rel_memory_address() && n.ends_with("!_CxxThrowException")) {
                            calls.extend(throw_info_functions(img, &f.insns, &ins));
                        }
                    }
                    FlowControl::ConditionalBranch => {
                        let t = ins.near_branch_target();
                        if m32 && outside(t) {
                            calls.insert(t); // emitted as a call: its code is not part of this function
                        } else {
                            f.leaders.insert(t);
                            work.push(t);
                        }
                        f.leaders.insert(next);
                    }
                    FlowControl::UnconditionalBranch => {
                        if m32 && !is_near(&ins) {
                            break; // a far jump: not lifted
                        }
                        let t = ins.near_branch_target();
                        if outside(t) {
                            calls.insert(t);
                        } else {
                            f.leaders.insert(t);
                            work.push(t);
                        }
                        break;
                    }
                    FlowControl::IndirectBranch => {
                        if m32 {
                            pending.push(ip);
                        } else {
                            let pe = ins.op0_kind() == OpKind::Register && !img.elf && !img.machine && !img.dos;
                            let found = if ins.op0_kind() == OpKind::Register { jump_table_any(img, &in_piece(&f.insns, own_piece(ip)), &ins, piece(ip).or_else(|| if img.elf { entries.range(entry + 1..).next().map(|&e| (entry, e)) } else { None }), false) }
                                else if img.elf { jump_table_abs64(img, &f.insns, &ins, entry).map(|t| (t, true)) } else { None };
                            match found {
                                // (a table read only while its entries looked like code, in a chunk of a function MSVC
                                // split: the chunk's family may say its bound, below)
                                Some((_, false)) if pe && chunk_context(img, ip).is_some() => retry.push(ip),
                                Some((ts, _)) => take_table!(ip, ins, ts),
                                // (PE: tried again once the rest of the function is decoded)
                                None => if pe { retry.push(ip); },
                            }
                        }
                        break;
                    }
                    // (one before another function's start, as a BUG()'s ud2 or the int3s between functions, ends this one)
                    FlowControl::Interrupt | FlowControl::Exception if img.machine && matches!(ins.mnemonic(), Mnemonic::Int3 | Mnemonic::Int | Mnemonic::Ud2 | Mnemonic::Into) => {
                        // (and int3 followed by int3 is padding: the fill between functions and up to an alignment)
                        if entries.contains(&next) || !img.is_code(next) || ins.mnemonic() == Mnemonic::Int3 && img.u8(next) == Some(0xCC) { break; }
                        // a handler may also come back there by a return, or past the 5-byte call or jump an int3 stands
                        // for (Linux emulates one at an int3 while it patches code, and so does its boot's self-test)
                        f.leaders.insert(next); f.rets.insert(next);
                        if ins.mnemonic() == Mnemonic::Int3 { f.leaders.insert(ip + 5); f.rets.insert(ip + 5); }
                    }
                    // a DOS app: `int n` calls DOS, the BIOS or the extender (rt/dos/), which return to the next instruction
                    FlowControl::Interrupt if img.dos && ins.mnemonic() == Mnemonic::Int => { f.leaders.insert(next); }
                    _ => break, // ret, int3, ud2, ...
                }
                // a machine's task switch (__switch_to_asm's load of the next task's stack): a new task starts after it
                if is_switch(img, &ins) { f.leaders.insert(next); f.rets.insert(next); }
                // a machine's halt: a snapshot taken while the CPU waits there goes on after it (rt/microvm-x64/snapshot.c)
                if img.machine && ins.mnemonic() == Mnemonic::Hlt && img.is_code(next) { f.leaders.insert(next); f.rets.insert(next); }
                // a machine's jump back: an interrupt is taken on it (rt/cpu.h POLL), and the code goes on at its target,
                // where the kernel may also send it back later (after a signal's handler): a return address
                if img.machine && matches!(ins.flow_control(), FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch) && ins.op0_kind() == OpKind::NearBranch64 && ins.near_branch_target() <= ip {
                    f.rets.insert(ins.near_branch_target());
                }
                if m32 && outside(next) {
                    break; // runs into another function: emitted as a call to it
                }
                ip = next;
            }
        }
        if !retry.is_empty() {
            let mut found_any = false;
            for ip in std::mem::take(&mut retry) {
                let ins = f.insns[&ip];
                let own = jump_table_any(img, &in_piece(&f.insns, own_piece(ip)), &ins, piece(ip), false);
                let found = if let Some((t, true)) = own { Some(t) } else {
                    // in a chunk of a function MSVC split (a cold part with an exception-table entry chained to the
                    // function's): with the code of the whole family, entered from the function; the function's own
                    // instructions replace what the family's sweep decoded across them
                    chunk_context(img, ip).and_then(|ctx| {
                        let mut all = (*ctx).clone();
                        for (&a, i) in &f.insns {
                            let over: Vec<u64> = all.range(a.saturating_sub(15)..i.next_ip()).filter(|(&b, j)| b != a && j.next_ip() > a).map(|(&b, _)| b).collect();
                            for b in over { all.remove(&b); }
                            all.insert(a, *i);
                        }
                        jump_table_any(img, &all, &ins, None, true)
                    }).map(|(t, _)| t).or(own.map(|(t, _)| t))
                };
                match found {
                    Some(ts) => { take_table!(ip, ins, ts); found_any = true; }
                    None => retry.push(ip),
                }
            }
            if found_any && pending.is_empty() { continue; }
        }
        if pending.is_empty() {
            break;
        }
        // 32-bit code: the jump tables, now that the code leading to each indirect jump is decoded; their targets
        // are decoded in turn, which may show more ways into a jump
        let mut data = Vec::new();
        for (ip, ts, d) in jump_tables32(img, &f, &pending) {
            data.extend(d);
            if f.tables.get(&ip) == Some(&ts) {
                continue;
            }
            for &t in &ts {
                if outside(t) {
                    calls.insert(t);
                } else if !f.insns.contains_key(&t) || !f.leaders.contains(&t) {
                    f.leaders.insert(t);
                    work.push(t);
                }
            }
            f.tables.insert(ip, ts);
        }
        f.data = data;
        if work.is_empty() {
            break;
        }
    }
    // an address taken is a function's start even when this function's code runs into it: after a call that does
    // not return (`call *__stack_chk_fail@GOT` is decoded as going on, into the next function), the next function's
    // code is decoded as this one's too, and a pointer to it (`lea rax,[rip+f]`, a callback) would find no entry
    // (libharfbuzz's hb_ot_layout_lookup_collect_glyphs)
    calls.extend(taken);
    (f, calls, refs)
}

struct Emit<'a> {
    /// the import slots bound to a function of another image lifted with this one (LF6): slot -> function
    bound: &'a BTreeMap<u64, u64>,
    trace_pc: bool,                    // --trace-pc: each block stores its address in rt_last_pc (the place a trap was)
    img: &'a Image,
    unimpl: BTreeMap<String, u32>,
    /// AVX-and-later instructions: lifted as traps (the virtual CPU does not report AVX, so code that checks
    /// CPUID never runs them; the rest of their function still runs)
    avx: u32,
    /// `jmp reg` with no table found: a tail call through a pointer, or a switch the lifter missed
    unresolved: u32,
    /// the entries that cut a function: a jump to one is a call. Every entry in 64-bit code, the hard ones in 32-bit code
    cut: &'a BTreeSet<u64>,
    /// the entries that read the flags before they write them (flags_in): a jump there passes them in `c->jf`
    flags_in: &'a BTreeSet<u64>,
    /// 32-bit code: the instructions already counted (an instruction can be in several functions there)
    counted: BTreeSet<u64>,
    /// 32-bit code: the indirect jumps left unresolved, and the count of jumps through a pointer in memory
    unresolved_at: BTreeSet<u64>,
    pointer_jumps: BTreeSet<u64>,
    /// the functions whose loops count their rounds (rare_funcs); None: every function's do
    rare: Option<BTreeSet<u64>>,
    /// what counts its rounds: the functions, their loops, and the loops among those with a call inside
    again: [u32; 3],
    /// The instruction that set the flags last in this block, when a condition can be read from its operands
    /// (lazy flags: `cmp a, b; jl` is `(s32)a < (s32)b`, not SF != OF of the flags computed one by one)
    lazy: Option<Lazy>,
}

/// A flag-setting instruction whose operands (or result) are kept in C locals named by its address: `za_<ip>`,
/// `zb_<ip>` (a subtraction's operands, an increment's operand) or `zr_<ip>` (a logical operation's result, an
/// addition's), of its width. A condition after it in the same block is a comparison of those; a label, or any
/// other instruction that writes a flag, ends it.
#[derive(Clone, Copy)]
struct Lazy { kind: LazyKind, bits: usize, ip: u64 }
#[derive(Clone, Copy, PartialEq)]
enum LazyKind { Sub, Add, Logic, IncDec }

impl Lazy {
    /// The condition as a comparison of the operands, or None where only the flags have it (OF, PF; the signed
    /// comparisons after an addition)
    fn cond(&self, cc: ConditionCode) -> Option<String> {
        use ConditionCode as C;
        let (n, ip) = (self.bits, self.ip);
        let (a, b, r) = (format!("za_{ip:x}"), format!("zb_{ip:x}"), format!("zr_{ip:x}"));
        let s = |v: &str| format!("(s{n}){v}");
        Some(match (self.kind, cc) {
            (LazyKind::Sub, C::e) => format!("({a}=={b})"),
            (LazyKind::Sub, C::ne) => format!("({a}!={b})"),
            (LazyKind::Sub, C::b) => format!("({a}<{b})"),
            (LazyKind::Sub, C::ae) => format!("({a}>={b})"),
            (LazyKind::Sub, C::be) => format!("({a}<={b})"),
            (LazyKind::Sub, C::a) => format!("({a}>{b})"),
            (LazyKind::Sub, C::l) => format!("({}<{})", s(&a), s(&b)),
            (LazyKind::Sub, C::ge) => format!("({}>={})", s(&a), s(&b)),
            (LazyKind::Sub, C::le) => format!("({}<={})", s(&a), s(&b)),
            (LazyKind::Sub, C::g) => format!("({}>{})", s(&a), s(&b)),
            (LazyKind::Sub, C::s) => format!("((s{n})(u{n})({a}-{b})<0)"),
            (LazyKind::Sub, C::ns) => format!("((s{n})(u{n})({a}-{b})>=0)"),
            (LazyKind::Add | LazyKind::Logic, C::e) => format!("({r}==0)"),
            (LazyKind::Add | LazyKind::Logic, C::ne) => format!("({r}!=0)"),
            (LazyKind::Add | LazyKind::Logic, C::s) => format!("({}<0)", s(&r)),
            (LazyKind::Add | LazyKind::Logic, C::ns) => format!("({}>=0)", s(&r)),
            (LazyKind::Add, C::b) => format!("({r}<{a})"),
            (LazyKind::Add, C::ae) => format!("({r}>={a})"),
            (LazyKind::Add, C::be) => format!("(({r}<{a})|({r}==0))"),
            (LazyKind::Add, C::a) => format!("!(({r}<{a})|({r}==0))"),
            // a logical operation clears CF and OF
            (LazyKind::Logic, C::b | C::o) => "0".into(),
            (LazyKind::Logic, C::ae | C::no) => "1".into(),
            (LazyKind::Logic, C::be) => format!("({r}==0)"),
            (LazyKind::Logic, C::a) => format!("({r}!=0)"),
            (LazyKind::Logic, C::l) => format!("({}<0)", s(&r)),
            (LazyKind::Logic, C::ge) => format!("({}>=0)", s(&r)),
            (LazyKind::Logic, C::le) => format!("({}<=0)", s(&r)),
            (LazyKind::Logic, C::g) => format!("({}>0)", s(&r)),
            (LazyKind::IncDec, C::e) => format!("({r}==0)"),
            (LazyKind::IncDec, C::ne) => format!("({r}!=0)"),
            (LazyKind::IncDec, C::s) => format!("({}<0)", s(&r)),
            (LazyKind::IncDec, C::ns) => format!("({}>=0)", s(&r)),
            _ => return None,
        })
    }
}

thread_local! {
    /// A DOS app (dos.rs): segment registers can hold selectors whose base is not 0 (the PSP's, the environment's, one
    /// for real-mode memory). ES, FS and GS overrides add their base; DS's is added in the functions that load DS
    /// (DOS_DS), the only ones where it can be anything but the flat data selector.
    static DOS: std::cell::Cell<bool> = const { std::cell::Cell::new(false) };
    static DOS_DS: std::cell::Cell<bool> = const { std::cell::Cell::new(false) };
    /// A DOS app's self-modifying code (dos.rs `patched`): the instruction being lifted has a displacement or an
    /// immediate the program writes over, (address, size) of each or 0; they are read from memory where it runs
    static PATCH: std::cell::Cell<[u64; 4]> = const { std::cell::Cell::new([0; 4]) };
}
/// The value of a patched field (PATCH): `size` bytes at `a`, sign-extended to `bits`
fn patched_field(a: u64, size: u64, bits: usize) -> String {
    // (+dos_code_delta: where a copy of the routine runs, the copy's own field: rt/dos/irq.c, code a program copies)
    // (an HMI driver's: +dos_blob_delta, where the program loaded it: rt/dos/blob.c)
    let d = if dos::BLOBS.lock().unwrap().iter().any(|(h, n, _)| a >= *h && a < h + n) { "dos_blob_delta" } else { "dos_code_delta" };
    let load = match size { 1 => format!("(s8)M8((u32)(0x{a:x} + {d}))"), 2 => format!("(s16)M16((u32)(0x{a:x} + {d}))"), _ => format!("(s32)M32((u32)(0x{a:x} + {d}))") };
    format!("(u{bits})(s{w})({load})", w = bits.max(8 * size as usize))
}
/// A DOS app's call: when the callee returned somewhere else, with this call's frame gone from the stack (a "call"
/// that is a jump out of a loop, its return address and the loop's pushes discarded: Daggerfall's 0x22a949), this
/// function is done too (its own return already happened in the guest): it returns, and its caller checks the same
fn dos_unwound(call: String, next: u64) -> String {
    if !DOS.with(|d| d.get()) { return call; }
    format!("{{u32 s_=(u32)R[RSP];{call}if(__builtin_expect(dos_rt!=0x{next:x}u&&(u32)R[RSP]>s_,0))return;}}")
}
/// A DOS app: the base a memory operand's segment adds (empty: none)
fn dos_seg(i: &Instruction) -> &'static str {
    if !DOS.with(|d| d.get()) { return ""; }
    match i.segment_prefix() {
        Register::ES => "c->sb[0]",
        Register::FS => "c->fs_base",
        Register::GS => "c->gs_base",
        Register::CS | Register::SS => "",
        Register::DS => if DOS_DS.with(|d| d.get()) { "c->sb[3]" } else { "" },
        _ => {
            let b = i.memory_base();
            if matches!(b, Register::ESP | Register::EBP | Register::SP | Register::BP) || !DOS_DS.with(|d| d.get()) { "" } else { "c->sb[3]" }
        }
    }
}
/// An instruction of 32-bit code (the decoder's mode is kept in each instruction).
fn is32(i: &Instruction) -> bool {
    i.code_size() == CodeSize::Code32
}

fn hle_on() -> bool { std::env::var("LIFTER_HLE").is_ok_and(|v| v == "1") }
/// LIFTER_HLE=1: the host's version of a C library function found by its bytes (`name` of the build `origin`), by
/// what it returns there: memcmp's difference of the bytes, zig's strcmp and strncmp -1/0/1, its bcmp 0/1
fn hle_op(name: &str, origin: &str) -> Option<&'static str> {
    let zig = origin.starts_with("zig-");
    Some(match name {
        "memcpy" => "memcpy", "memmove" => "memmove", "memset" => "memset", "strlen" => "strlen",
        "memcmp" => "memcmp",
        "bcmp" if zig => "bcmp01",
        "strcmp" if zig => "strcmp1",
        "strncmp" if zig => "strncmp1",
        _ => return None,
    })
}

/// LIFTER_IC=1: a Linux app's indirect calls and jumps through their own cache of the last target (rt/cpu.h IC_CALL)
fn ic_on() -> bool { std::env::var("LIFTER_IC").map(|v| v == "1").unwrap_or(false) }
/// LIFTER_REGSETS: for each function, the general registers it may read (`.0`) and write (`.1`) as bit masks (bit n:
/// R[n]), its own instructions' and those of the functions it calls or jumps to, to a fixed point. Flow-insensitive:
/// a register read anywhere counts, also one only pushed to be popped back, and a write of 8 or 16 bits reads the
/// rest. Anything else that may read or write c->r (an indirect call or jump that is no jump table of the function, a
/// call or jump to no function, a system call, an interrupt, a stop) counts as all sixteen. RSP is always in both.
fn regsets(funcs: &BTreeMap<u64, Func>) -> std::collections::HashMap<u64, (u16, u16)> {
    let fine = std::env::var("LIFTER_REGSETS_SYSCALL").as_deref() != Ok("all");
    const ALL: u16 = 0xFFFF;
    const SP: u16 = 1 << 4;
    let mut info = InstructionInfoFactory::new();
    let mut own: BTreeMap<u64, (u16, u16, Vec<u64>)> = BTreeMap::new();
    for (&a, f) in funcs {
        let (mut rd, mut wr, mut edges) = (SP, SP, Vec::new());
        let out = |t: u64, rd: &mut u16, wr: &mut u16, edges: &mut Vec<u64>| {
            if funcs.contains_key(&t) { edges.push(t); } else { *rd = ALL; *wr = ALL; }
        };
        for i in f.insns.values() {
            // (a Linux app's system call reads rax and its six arguments and writes rax, rt/linux-x64 rt_syscall; a
            // trap ends the run: LIFTER_REGSETS_SYSCALL=all as anything else)
            if fine && i.mnemonic() == Mnemonic::Syscall { rd |= 1 | 1 << 7 | 1 << 6 | 1 << 2 | 1 << 10 | 1 << 8 | 1 << 9; wr |= 1; continue; }
            if fine && matches!(i.mnemonic(), Mnemonic::Ud2 | Mnemonic::Int3) { continue; }
            match i.flow_control() {
                FlowControl::IndirectCall | FlowControl::Interrupt | FlowControl::Exception => { rd = ALL; wr = ALL; }
                FlowControl::IndirectBranch if !f.tables.contains_key(&i.ip()) => { rd = ALL; wr = ALL; }
                FlowControl::Call => { if is_near(i) { out(i.near_branch_target(), &mut rd, &mut wr, &mut edges); } else { rd = ALL; wr = ALL; } }
                FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch if is_near(i) && !f.insns.contains_key(&i.near_branch_target()) => out(i.near_branch_target(), &mut rd, &mut wr, &mut edges),
                _ => {}
            }
            if matches!(i.mnemonic(), Mnemonic::Syscall | Mnemonic::Sysenter | Mnemonic::Int | Mnemonic::Int1 | Mnemonic::Int3 | Mnemonic::Into | Mnemonic::Ud2 | Mnemonic::Hlt) { rd = ALL; wr = ALL; }
            // what runs on past the instruction: into another function (emitted as a call of it) or out of the code
            if !matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::Return | FlowControl::IndirectBranch | FlowControl::Exception | FlowControl::Interrupt) && !f.insns.contains_key(&i.next_ip()) {
                out(i.next_ip(), &mut rd, &mut wr, &mut edges);
            }
            for u in info.info(i).used_registers() {
                let r = u.register();
                if !r.full_register().is_gpr64() { continue; }
                let bit = 1u16 << r.full_register().number();
                let (reads, writes) = match u.access() {
                    OpAccess::Read | OpAccess::CondRead => (true, false),
                    OpAccess::Write | OpAccess::CondWrite => (r.size() < 4 || u.access() == OpAccess::CondWrite, true),
                    OpAccess::ReadWrite | OpAccess::ReadCondWrite => (true, true),
                    _ => (true, true),
                };
                if reads { rd |= bit; }
                if writes { wr |= bit; }
            }
        }
        if !f.alts.is_empty() { rd = ALL; wr = ALL; }
        own.insert(a, (rd, wr, edges));
    }
    let pres = if std::env::var("LIFTER_REGSETS_SAVED").as_deref() == Ok("0") { BTreeMap::new() } else { saved_regs(funcs) };
    let keep = |a: u64| !pres.get(&a).copied().unwrap_or(0);
    let mut sets: std::collections::HashMap<u64, (u16, u16)> = own.iter().map(|(&a, o)| (a, (o.0, o.1 & keep(a)))).collect();
    loop {
        let mut changed = false;
        for (&a, (_, _, edges)) in &own {
            let (mut rd, mut wr) = sets[&a];
            for t in edges { let (r2, w2) = sets[t]; rd |= r2; wr |= w2; }
            wr &= keep(a);
            if (rd, wr) != sets[&a] { sets.insert(a, (rd, wr)); changed = true; }
        }
        if !changed { break; }
    }
    if std::env::var_os("LIFTER_LIST_REGSETS").is_some() {
        for (a, (r, w)) in &sets { eprintln!("regsets 0x{a:x} read {r:04x} write {w:04x}"); }
    }
    sets
}
/// The callee-saved registers (rbx, rbp, r12-r15) each function gives back as it was entered with (LIFTER_REGSETS:
/// they are none of what it writes), by a walk of its instructions that follows where each one's value on entry is:
/// in the register, or in a slot of the stack (by its offset from rsp on entry), through pushes, pops, rsp's moves
/// by an immediate and the frame pointer (`mov rbp,rsp`, `leave`, `lea rsp,[rbp+d]`). A call keeps those the callee
/// gives back (the greatest fixed point: a recursion is taken to); an indirect call none. At each exit (a return, a
/// jump or running on into another function, which must give it back too) rsp is as on entry and the register holds
/// its value. A function with landing pads, soft entries or an indirect jump out: none. (Stores to the stack are taken
/// not to touch the slots: compiled code does not.)
/// an indirect jump without a table just after an epilogue (a pop, leave or `add rsp`): a tail call through a function
/// pointer (LIFTER_LIVEOUT's ABI reading)
fn is_tail_ind(ip: u64, f: &Func) -> bool {
    f.insns.range(..ip).next_back().is_some_and(|(_, p)| p.next_ip() == ip && (matches!(p.mnemonic(), Mnemonic::Pop | Mnemonic::Leave)
        || (p.mnemonic() == Mnemonic::Add && p.op0_kind() == OpKind::Register && p.op0_register() == Register::RSP)))
}

fn saved_regs(funcs: &BTreeMap<u64, Func>) -> BTreeMap<u64, u16> { saved_regs_t(funcs, false) }

/// (ind_tail: a tail call through a function pointer, is_tail_ind, keeps what the ABI says a callee keeps)
fn saved_regs_t(funcs: &BTreeMap<u64, Func>, ind_tail: bool) -> BTreeMap<u64, u16> {
    const CAND: u16 = 1 << 3 | 1 << 5 | 1 << 12 | 1 << 13 | 1 << 14 | 1 << 15;
    #[derive(Clone, PartialEq)]
    struct St { off: Option<i64>, fp: Option<i64>, has: u16, slot: [Option<i64>; 16] }
    let meet = |a: &St, b: &St| -> St {
        let mut slot = [None; 16];
        for r in 0..16 { if a.slot[r] == b.slot[r] { slot[r] = a.slot[r]; } }
        St { off: if a.off == b.off { a.off } else { None }, fp: if a.fp == b.fp { a.fp } else { None }, has: a.has & b.has, slot }
    };
    let mut info = InstructionInfoFactory::new();
    let mut pres: BTreeMap<u64, u16> = funcs.iter().map(|(&a, f)| (a, if f.pads.is_empty() && f.alts.is_empty() { CAND } else { 0 })).collect();
    loop {
        let mut changed = false;
        for (&a, f) in funcs {
            if pres[&a] == 0 { continue; }
            let mut m = pres[&a];
            let mut st: BTreeMap<u64, St> = BTreeMap::new();
            st.insert(a, St { off: Some(0), fp: None, has: CAND, slot: [None; 16] });
            let mut work: Vec<u64> = vec![a];
            let exit = |s: &St, t: Option<u64>, m: &mut u16| {
                if s.off != Some(0) { *m = 0; return; }
                *m &= s.has;
                if let Some(t) = t { *m &= pres.get(&t).copied().unwrap_or(0); }
            };
            while let Some(ip) = work.pop() {
                if m == 0 { break; }
                let i = f.insns[&ip];
                let mut s = st[&ip].clone();
                let reg = |i: &Instruction| (i.op_count() >= 1 && i.op0_kind() == OpKind::Register && i.op0_register().size() == 8).then(|| gpr(i.op0_register()));
                let mn = i.mnemonic();
                let mut ok = true;
                match mn {
                    Mnemonic::Push => {
                        s.off = s.off.map(|o| o - 8);
                        if let Some(r) = reg(&i) { if s.has >> r & 1 != 0 { s.slot[r] = s.off; } }
                    }
                    Mnemonic::Pop => {
                        if let Some(r) = reg(&i) {
                            let back = s.off.is_some() && s.slot[r] == s.off;
                            if back { s.has |= 1 << r; } else { s.has &= !(1 << r); }
                            if r == 5 { s.fp = None; }
                            if r == 4 { ok = false; }
                        }
                        s.off = s.off.map(|o| o + 8);
                    }
                    Mnemonic::Pushfq => s.off = s.off.map(|o| o - 8),
                    Mnemonic::Popfq => s.off = s.off.map(|o| o + 8),
                    Mnemonic::Leave => {
                        s.off = s.fp;
                        let back = s.off.is_some() && s.slot[5] == s.off;
                        if back { s.has |= 1 << 5; } else { s.has &= !(1 << 5); }
                        s.fp = None;
                        s.off = s.off.map(|o| o + 8);
                    }
                    _ => {
                        let mut rsp_w = false;
                        for u in info.info(&i).used_registers() {
                            let r = u.register();
                            if !r.full_register().is_gpr64() || matches!(u.access(), OpAccess::Read | OpAccess::CondRead | OpAccess::NoMemAccess) { continue; }
                            let n = r.full_register().number();
                            if n == 4 { rsp_w = true; } else {
                                s.has &= !(1u16 << n);
                                if n == 5 { s.fp = if mn == Mnemonic::Mov && i.op1_kind() == OpKind::Register && i.op1_register() == Register::RSP && i.op0_register() == Register::RBP { s.off } else { None }; }
                            }
                        }
                        if rsp_w && !matches!(i.flow_control(), FlowControl::Call | FlowControl::IndirectCall | FlowControl::Return) {
                            let imm = matches!(i.op1_kind(), OpKind::Immediate8to64 | OpKind::Immediate32to64 | OpKind::Immediate8 | OpKind::Immediate32).then(|| i.immediate(1) as i64);
                            s.off = match (mn, imm) {
                                (Mnemonic::Sub, Some(k)) if i.op0_register() == Register::RSP => s.off.map(|o| o - k),
                                (Mnemonic::Add, Some(k)) if i.op0_register() == Register::RSP => s.off.map(|o| o + k),
                                (Mnemonic::Mov, _) if i.op0_register() == Register::RSP && i.op1_kind() == OpKind::Register && i.op1_register() == Register::RBP => s.fp,
                                (Mnemonic::Lea, _) if i.op0_register() == Register::RSP && i.memory_base() == Register::RBP && i.memory_index() == Register::None => s.fp.map(|o| o + i.memory_displacement64() as i64),
                                _ => None,
                            };
                        }
                    }
                }
                if !ok { m = 0; break; }
                let fc = i.flow_control();
                if fc == FlowControl::Call { if is_near(&i) { s.has &= pres.get(&i.near_branch_target()).copied().unwrap_or(0) | !CAND; } else { s.has &= !CAND; } }
                if fc == FlowControl::IndirectCall { s.has &= !CAND; }
                let mut succ: Vec<u64> = Vec::new();
                match fc {
                    FlowControl::Return => { exit(&s, None, &mut m); }
                    FlowControl::IndirectBranch => match f.tables.get(&ip) { Some(ts) => succ.extend(ts.iter().copied()), None => if ind_tail && is_tail_ind(ip, f) { exit(&s, None, &mut m) } else { m = 0 } },
                    FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch => {
                        let t = if is_near(&i) { Some(i.near_branch_target()) } else { None };
                        match t { Some(t) if f.insns.contains_key(&t) => succ.push(t), Some(t) => exit(&s, Some(t), &mut m), None => m = 0 }
                        if fc == FlowControl::ConditionalBranch { succ.push(i.next_ip()); }
                    }
                    FlowControl::Exception | FlowControl::Interrupt if !matches!(mn, Mnemonic::Syscall) => {}
                    _ => succ.push(i.next_ip()),
                }
                for t in succ {
                    if !f.insns.contains_key(&t) { exit(&s, Some(t), &mut m); continue; }
                    let n = match st.get(&t) { Some(o) => meet(o, &s), None => s.clone() };
                    if st.get(&t) != Some(&n) { st.insert(t, n); work.push(t); }
                }
            }
            if m != pres[&a] { pres.insert(a, m); changed = true; }
        }
        if !changed { break; }
    }
    if std::env::var_os("LIFTER_LIST_REGSETS").is_some() { for (a, m) in &pres { if *m != 0 { eprintln!("saved 0x{a:x} {m:04x}"); } } }
    pres
}
/// LIFTER_LIVEOUT=1 (a Linux app's): for each function, the general registers some caller may read after it returns
/// (bit n: R[n]): what is live at the return addresses of its direct calls, by a backward walk of each caller's
/// instructions (a call keeps what is live after it and adds what the callee may read, regsets; a jump out to another
/// function adds what that one may read, and that function's returns give back what this one's do). A function whose
/// address is in the image (any 4 bytes of a section, code or data, or a RIP-relative operand: an indirect call may
/// reach it), the entry, setjmp and its kind, and one no direct call or jump reaches: all sixteen. None at all with
/// landing pads (an unwinder reads registers at a pad no walk here reaches) or soft entries.
fn liveout(funcs: &BTreeMap<u64, Func>, img: &Image) -> std::collections::HashMap<u64, u16> {
    const ALL: u16 = 0xFFFF;
    const SP: u16 = 1 << 4;
    let mut lo: std::collections::HashMap<u64, u16> = funcs.keys().map(|&a| (a, 0)).collect();
    if funcs.values().any(|f| !f.pads.is_empty() || !f.alts.is_empty()) || img.bits != 64 {
        for v in lo.values_mut() { *v = ALL; }
        return lo;
    }
    // addresses taken: 4 bytes anywhere in the image that are a function's start, or a RIP-relative operand's address
    let mut taken: BTreeSet<u64> = BTreeSet::new();
    for (va, bytes, _) in &img.sections {
        for k in 0..bytes.len().saturating_sub(3) {
            let v = u64::from(u32::from_le_bytes([bytes[k], bytes[k + 1], bytes[k + 2], bytes[k + 3]]));
            if lo.contains_key(&v) { taken.insert(v); }
        }
        let _ = va;
    }
    let mut reached: BTreeSet<u64> = BTreeSet::new();
    for f in funcs.values() {
        for i in f.insns.values() {
            if i.is_ip_rel_memory_operand() { taken.insert(i.ip_rel_memory_address()); }
            match i.flow_control() {
                FlowControl::Call | FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch if is_near(i) && !f.insns.contains_key(&i.near_branch_target()) => { reached.insert(i.near_branch_target()); }
                _ => {}
            }
            if !matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::Return | FlowControl::IndirectBranch | FlowControl::Exception | FlowControl::Interrupt) && !f.insns.contains_key(&i.next_ip()) { reached.insert(i.next_ip()); }
        }
        for ts in f.tables.values() { for t in ts { if !f.insns.contains_key(t) { reached.insert(*t); } } }
    }
    let abi = std::env::var("LIFTER_LIVEOUT_ABI").as_deref() != Ok("0");
    let dead0 = std::env::var("LIFTER_LIVEOUT_DEAD").as_deref() != Ok("0");
    let why: Option<u64> = std::env::var("LIFTER_LIVEOUT_WHY").ok().and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok());
    // (and an indirect call reads what the ABI passes in: rdi, rsi, rdx, rcx, r8, r9, al for varargs, rsp)
    const ABI_IN: u16 = 1 | 1 << 1 | 1 << 2 | 1 << 4 | 1 << 6 | 1 << 7 | 1 << 8 | 1 << 9;
    for (&a, v) in lo.iter_mut() {
        // (a function whose address is taken is called as the ABI says, by compiled code: its caller reads rax, rdx and
        // the registers a callee gives back, rbx, rbp, rsp, r12-r15; LIFTER_LIVEOUT_ABI=0: all)
        if taken.contains(&a) || a == img.entry || img.jumps.contains_key(&a) || !reached.contains(&a) {
            *v = if taken.contains(&a) && a != img.entry && !img.jumps.contains_key(&a) && abi { 0xF03D }
                // (one nothing reaches, no address of it anywhere in the image, not the entry: dead, it returns to no one;
                // LIFTER_LIVEOUT_DEAD=0: all)
                else if !taken.contains(&a) && !reached.contains(&a) && a != img.entry && !img.jumps.contains_key(&a) && dead0 { 0 }
                else { ALL };
            if std::env::var_os("LIFTER_LIST_LIVEOUT").is_some() { eprintln!("liveall 0x{a:x} taken {} reached {}", taken.contains(&a), reached.contains(&a)); }
        }
    }
    // a system call whose number is set just before it (`mov $n,%eax`, nothing in between writes rax): rax and only
    // the arguments that call has (rt_syscall and a kernel read the others and do nothing with them)
    let mut sys_in: std::collections::HashMap<u64, u16> = std::collections::HashMap::new();
    {
        const ARGS: [u16; 7] = [0, 1 << 7, 1 << 7 | 1 << 6, 1 << 7 | 1 << 6 | 1 << 2, 1 << 7 | 1 << 6 | 1 << 2 | 1 << 10, 1 << 7 | 1 << 6 | 1 << 2 | 1 << 10 | 1 << 8, 1 << 7 | 1 << 6 | 1 << 2 | 1 << 10 | 1 << 8 | 1 << 9];
        let arity = |n: u64| -> Option<usize> { Some(match n {
            39 | 57 | 58 | 102 | 104 | 107 | 108 | 110 | 186 | 15 | 24 => 0,
            3 | 12 | 22 | 32 | 60 | 63 | 74 | 87 | 218 | 231 => 1,
            4 | 5 | 6 | 11 | 21 | 33 | 35 | 62 | 77 | 79 | 82 | 83 | 96 | 158 | 200 | 228 | 293 => 2,
            0 | 1 | 2 | 7 | 8 | 10 | 16 | 19 | 20 | 28 | 59 | 72 | 89 | 217 | 234 | 263 | 292 | 318 => 3,
            13 | 14 | 17 | 18 | 61 | 230 | 257 | 262 | 302 | 334 => 4,
            23 | 25 | 56 => 5,
            _ => return None,
        }) };
        for f in funcs.values() {
            for (&ip, i) in &f.insns {
                if i.mnemonic() != Mnemonic::Syscall { continue; }
                // back through this block's instructions (none a leader past the first) to the write of rax
                for (&pa, p) in f.insns.range(..ip).rev().take(12) {
                    if p.next_ip() != f.insns.range(pa..).nth(1).map_or(0, |x| *x.0) { break; }
                    let writes_rax = info_rax(p);
                    if writes_rax {
                        if p.mnemonic() == Mnemonic::Mov && p.op0_kind() == OpKind::Register && matches!(p.op0_register(), Register::EAX | Register::RAX) && matches!(p.op1_kind(), OpKind::Immediate32 | OpKind::Immediate32to64) {
                            if let Some(n) = arity(p.immediate(1)) { sys_in.insert(ip, 1 | ARGS[n]); }
                        }
                        break;
                    }
                    if f.leaders.contains(&pa) { break; }
                }
            }
        }
    }
    let mut info = InstructionInfoFactory::new();
    // each instruction's own (uses, kills)
    let mut uk: std::collections::HashMap<u64, (u16, u16)> = std::collections::HashMap::new();
    let va = std::env::var("LIFTER_LIVEOUT_VA").as_deref() != Ok("0") && abi;
    for (&fa, f) in funcs {
        // a varargs function's prologue (`test %al,%al`, then `movaps %xmm0` to the save area, in its first 24
        // instructions): its stores of argument registers to memory before that test are no reads (as the ABI says, it
        // reads through va_arg only what its caller passed)
        let va_end: Option<u64> = va.then(|| {
            let v: Vec<(&u64, &Instruction)> = f.insns.range(fa..).take(24).collect();
            let t = v.iter().position(|(_, i)| i.mnemonic() == Mnemonic::Test && i.op_count() == 2 && i.op0_kind() == OpKind::Register && i.op0_register() == Register::AL && i.op1_kind() == OpKind::Register && i.op1_register() == Register::AL)?;
            v[t + 1..].iter().take(3).any(|(_, i)| matches!(i.mnemonic(), Mnemonic::Movaps | Mnemonic::Movups) && i.op1_kind() == OpKind::Register && i.op1_register() == Register::XMM0).then(|| *v[t].0)
        }).flatten();
        for (&ip, i) in &f.insns {
            let (mut u, mut k) = (0u16, 0u16);
            if let Some(e) = va_end {
                if ip < e && i.mnemonic() == Mnemonic::Mov && i.op_count() == 2 && i.op0_kind() == OpKind::Memory && i.op1_kind() == OpKind::Register && i.op1_register().size() == 8
                    && matches!(i.op1_register(), Register::RSI | Register::RDX | Register::RCX | Register::R8 | Register::R9)
                    && i.memory_base() != i.op1_register() && i.memory_index() != i.op1_register() {
                    let b = info.info(i).used_registers().iter().filter(|x| x.register().full_register().is_gpr64() && x.access() == OpAccess::Read && x.register() != i.op1_register()).fold(0u16, |m, x| m | 1 << x.register().full_register().number());
                    uk.insert(ip, (b, 0));
                    continue;
                }
            }
            for x in info.info(i).used_registers() {
                let r = x.register();
                if !r.full_register().is_gpr64() { continue; }
                let bit = 1u16 << r.full_register().number();
                match x.access() {
                    OpAccess::Write if r.size() >= 4 => k |= bit,
                    OpAccess::NoMemAccess => {}
                    _ => u |= bit,
                }
            }
            // (xor r,r and sub r,r of a register with itself: a zero, no read)
            if matches!(i.mnemonic(), Mnemonic::Xor | Mnemonic::Sub) && i.op_count() == 2 && i.op0_kind() == OpKind::Register && i.op1_kind() == OpKind::Register
                && i.op0_register() == i.op1_register() && i.op0_register().size() >= 4 && i.op0_register().full_register().is_gpr64() {
                let bit = 1u16 << gpr(i.op0_register());
                u &= !bit; k |= bit;
            }
            uk.insert(ip, (u, k & !u));
        }
    }
    // the registers live before each instruction of f, when its returns give back `ret` (and a jump out to another
    // function: what that one reads first, and `ret` through it); a call: what is live after it and what the callee
    // reads first (ue), an indirect call what any function whose address is taken reads first
    // (a push of a register f gives back, saved_regs: a read of it only when its returns give it back; the push and
    // its pop keep the value for the caller)
    // an indirect jump without a table just after the epilogue: a tail call, through a function pointer, which compiled
    // code makes as the ABI says (it reads what an indirect call does, keeps what a callee keeps; what its target gives
    // back comes from that target's returns); LIFTER_LIVEOUT_TAIL=0: all
    let tail = abi && std::env::var("LIFTER_LIVEOUT_TAIL").as_deref() != Ok("0");
    let tail_ind = |ip: u64, f: &Func| tail && is_tail_ind(ip, f);
    // (LIFTER_LIVEOUT_CALLABI=1: a direct call's return address reads only what the ABI gives back, rax, rdx and what a
    // callee keeps: compiled code reads no other register a call leaves before it writes it; clang makes no
    // interprocedural register allocation, GCC's -fipa-ra does, and hand-written assembly need not)
    let callabi = abi && std::env::var("LIFTER_LIVEOUT_CALLABI").as_deref() == Ok("1");
    const CALL_OUT: u16 = 0xF03D;
    let pres = saved_regs_t(funcs, tail);
    if std::env::var_os("LIFTER_LIST_LIVEOUT").is_some() { for (a, m) in &pres { eprintln!("pres 0x{a:x} {m:04x}"); } }
    let walk = |a: u64, f: &Func, ret: u16, ue: &std::collections::HashMap<u64, u16>, ue_ind: u16| -> BTreeMap<u64, u16> {
        let keep = pres.get(&a).copied().unwrap_or(0) & !ret;
        let mut live: BTreeMap<u64, u16> = BTreeMap::new();
        loop {
            let mut changed = false;
            for (&ip, i) in f.insns.iter().rev() {
                let at = |t: u64, live: &BTreeMap<u64, u16>| -> u16 {
                    if f.insns.contains_key(&t) { live.get(&t).copied().unwrap_or(0) } else if let Some(&u) = ue.get(&t) { u | ret } else { ALL }
                };
                let next = i.next_ip();
                let out: u16 = if i.mnemonic() == Mnemonic::Syscall {
                    at(next, &live) | sys_in.get(&ip).copied().unwrap_or(1 | 1 << 7 | 1 << 6 | 1 << 2 | 1 << 10 | 1 << 8 | 1 << 9)
                } else if matches!(i.mnemonic(), Mnemonic::Ud2 | Mnemonic::Int3) {
                    0
                } else { match i.flow_control() {
                    FlowControl::Return => ret | SP,
                    FlowControl::Call if is_near(i) && ue.contains_key(&i.near_branch_target()) => at(next, &live) | ue[&i.near_branch_target()],
                    FlowControl::IndirectCall => at(next, &live) | ue_ind,
                    FlowControl::Call | FlowControl::Interrupt | FlowControl::Exception => ALL,
                    FlowControl::IndirectBranch => match f.tables.get(&ip) { Some(ts) => ts.iter().fold(0, |m, &t| m | at(t, &live)), None => if tail_ind(ip, f) { ue_ind | ret } else { ALL } },
                    FlowControl::UnconditionalBranch => if is_near(i) { at(i.near_branch_target(), &live) } else { ALL },
                    FlowControl::ConditionalBranch => (if is_near(i) { at(i.near_branch_target(), &live) } else { ALL }) | at(next, &live),
                    _ => at(next, &live),
                } };
                let (mut u, k) = uk[&ip];
                if i.mnemonic() == Mnemonic::Push && i.op0_kind() == OpKind::Register && i.op0_register().size() == 8 { u &= !(keep & 1 << gpr(i.op0_register())); }
                let v = (out & !k) | u | SP;
                if live.get(&ip) != Some(&v) { live.insert(ip, v); changed = true; }
            }
            if !changed { break; }
        }
        live
    };
    // what each function reads before it writes it (its returns give back nothing), to a fixed point from none
    let mut ue: std::collections::HashMap<u64, u16> = funcs.keys().map(|&a| (a, SP)).collect();
    let mut rounds = 0;
    loop {
        rounds += 1;
        let ue_ind = if abi { ABI_IN } else { taken.iter().filter_map(|t| ue.get(t)).fold(SP, |m, &u| m | u) };
        let mut changed = false;
        for (&a, f) in funcs {
            let v = walk(a, f, 0, &ue, ue_ind).get(&a).copied().unwrap_or(ALL);
            if v != ue[&a] { ue.insert(a, v); changed = true; }
        }
        if !changed { break; }
    }
    let ue_ind = if abi { ABI_IN } else { taken.iter().filter_map(|t| ue.get(t)).fold(SP, |m, &u| m | u) };
    if std::env::var_os("LIFTER_LIST_LIVEOUT").is_some() { eprintln!("ue_ind {ue_ind:04x}"); }
    if let Some(w) = std::env::var("LIFTER_LIVEOUT_UEWHY").ok().and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok()) {
        if let Some(f) = funcs.get(&w) {
            let live = walk(w, f, 0, &ue, ue_ind);
            for (&ip, i) in &f.insns {
                let (u, k) = uk[&ip];
                let c = match i.flow_control() { FlowControl::Call | FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch if is_near(i) && !f.insns.contains_key(&i.near_branch_target()) => format!(" -> 0x{:x} ue {:04x}", i.near_branch_target(), ue.get(&i.near_branch_target()).copied().unwrap_or(ALL)), FlowControl::IndirectCall | FlowControl::IndirectBranch => format!(" indirect tables {}", f.tables.get(&ip).map_or(0, |t| t.len())), _ => String::new() };
                eprintln!("uewhy 0x{ip:x} live {:04x} u {u:04x} k {k:04x} {i}{c}", live.get(&ip).copied().unwrap_or(0));
            }
        }
    }
    loop {
        rounds += 1;
        let mut add: Vec<(u64, u16)> = Vec::new();
        for (&a, f) in funcs {
            let lo_f = lo[&a];
            let live = walk(a, f, lo_f, &ue, ue_ind);
            for (&ip, i) in &f.insns {
                let next = i.next_ip();
                let at = |t: u64| if f.insns.contains_key(&t) { live.get(&t).copied().unwrap_or(0) } else { ALL };
                match i.flow_control() {
                    FlowControl::Call if is_near(i) && i.mnemonic() != Mnemonic::Syscall && funcs.contains_key(&i.near_branch_target()) => {
                        if why == Some(i.near_branch_target()) { eprintln!("why call at 0x{ip:x} in 0x{a:x} (lo {lo_f:04x}): {:04x}", at(next)); }
                        add.push((i.near_branch_target(), if callabi { at(next) & CALL_OUT } else { at(next) }))
                    }
                    FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch if is_near(i) && !f.insns.contains_key(&i.near_branch_target()) => add.push((i.near_branch_target(), lo_f)),
                    _ => {}
                }
                if !matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::Return | FlowControl::IndirectBranch | FlowControl::Exception | FlowControl::Interrupt) && !f.insns.contains_key(&next) { add.push((next, lo_f)); }
                if let Some(ts) = f.tables.get(&ip) { for &t in ts { if !f.insns.contains_key(&t) { add.push((t, lo_f)); } } }
            }
        }
        let mut changed = false;
        for (t, m) in add {
            if why == Some(t) && m != lo.get(&t).copied().unwrap_or(0) { eprintln!("why 0x{t:x} += {m:04x}"); }
            if let Some(v) = lo.get_mut(&t) { let n = *v | m | SP; if n != *v { *v = n; changed = true; } }
        }
        if !changed { break; }
    }
    if std::env::var_os("LIFTER_LIST_LIVEOUT").is_some() { for (a, m) in &ue { eprintln!("ue 0x{a:x} {m:04x}"); } }
    // (LIFTER_LIVEOUT_FORCE=hex, an upper bound test only, not sound: every function gives back at most these)
    if let Some(m) = std::env::var("LIFTER_LIVEOUT_FORCE").ok().and_then(|v| u16::from_str_radix(&v, 16).ok()) { 
        let r: Vec<u64> = std::env::var("LIFTER_LIVEOUT_FORCE_IN").ok().map(|v| v.split(':').filter_map(|x| u64::from_str_radix(x.trim_start_matches("0x"), 16).ok()).collect()).unwrap_or_default();
        for (a, v) in lo.iter_mut() { if r.len() < 2 || (*a >= r[0] && *a < r[1]) { *v &= m; } } }
    if std::env::var_os("LIFTER_LIST_LIVEOUT").is_some() { for (a, m) in &lo { eprintln!("liveout 0x{a:x} {m:04x}"); } }
    let n = lo.values().filter(|&&m| m != ALL).count();
    eprintln!("liveout: {n} of {} functions give back fewer than all registers ({rounds} rounds)", lo.len());
    lo
}
/// LIFTER_ZEXT=1: before each instruction, the registers whose upper 32 bits are known zero (bit n: R[n]), a forward
/// walk of each function from none at its entry: a 32-bit write (cmov too) sets it, an 8- or 16-bit one keeps it, a
/// 64-bit one only when the value fits (mov of a small immediate, movzx, xor/sub of itself), a call or anything else
/// that is no plain instruction clears all; where paths meet, what all agree on
static ZEXT: std::sync::OnceLock<std::collections::HashMap<u64, u16>> = std::sync::OnceLock::new();
fn zext_regs(funcs: &BTreeMap<u64, Func>) -> std::collections::HashMap<u64, u16> {
    let mut info = InstructionInfoFactory::new();
    let mut all: std::collections::HashMap<u64, u16> = std::collections::HashMap::new();
    for (&a, f) in funcs {
        if !f.pads.is_empty() || !f.alts.is_empty() { continue; }
        let mut st: BTreeMap<u64, u16> = BTreeMap::new();
        st.insert(a, 0);
        let mut work = vec![a];
        while let Some(ip) = work.pop() {
            let Some(i) = f.insns.get(&ip) else { continue };
            let mut m = st[&ip];
            let mn = i.mnemonic();
            if matches!(i.flow_control(), FlowControl::Next | FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch | FlowControl::IndirectBranch) {
                for u in info.info(i).used_registers() {
                    let r = u.register();
                    if !r.full_register().is_gpr64() || matches!(u.access(), OpAccess::Read | OpAccess::CondRead | OpAccess::NoMemAccess) { continue; }
                    let bit = 1u16 << r.full_register().number();
                    let cond = matches!(u.access(), OpAccess::CondWrite | OpAccess::ReadCondWrite);
                    // (the width of the write: that of the explicit register operand it is; an implicit one: unknown)
                    let explicit = (0..i.op_count()).find(|&k| i.op_kind(k) == OpKind::Register && i.op_register(k).full_register() == r.full_register()).map(|k| i.op_register(k));
                    let Some(r) = explicit else { m &= !bit; continue };
                    match r.size() {
                        4 if !cond || (mn as u32 >= Mnemonic::Cmova as u32 && mn as u32 <= Mnemonic::Cmovs as u32) => m |= bit,
                        1 | 2 => {}
                        8 if !cond && i.op_count() >= 1 && i.op0_kind() == OpKind::Register && i.op0_register() == r && (
                            (mn == Mnemonic::Mov && matches!(i.op_kind(1), OpKind::Immediate32to64 | OpKind::Immediate64) && i.immediate(1) <= 0xFFFF_FFFF)
                            || (mn == Mnemonic::Movzx)
                            || (matches!(mn, Mnemonic::Xor | Mnemonic::Sub) && i.op_kind(1) == OpKind::Register && i.op_register(1) == r)) => m |= bit,
                        _ => m &= !bit,
                    }
                }
            } else { m = 0; }
            let mut succ: Vec<u64> = Vec::new();
            match i.flow_control() {
                FlowControl::Return | FlowControl::Exception | FlowControl::Interrupt => {}
                FlowControl::IndirectBranch => { if let Some(ts) = f.tables.get(&ip) { succ.extend(ts.iter().copied()); } }
                FlowControl::UnconditionalBranch => { if is_near(i) { succ.push(i.near_branch_target()); } }
                FlowControl::ConditionalBranch => { if is_near(i) { succ.push(i.near_branch_target()); } succ.push(i.next_ip()); }
                _ => succ.push(i.next_ip()),
            }
            for t in succ {
                if !f.insns.contains_key(&t) { continue; }
                let n = st.get(&t).map_or(m, |&o| o & m);
                if st.get(&t) != Some(&n) { st.insert(t, n); work.push(t); }
            }
        }
        // (an entry other than the function's own, a landing pad or a resume point: what is in the registers there is
        // whatever ran before: none)
        for l in &f.rets { st.insert(*l, 0); }
        if std::env::var_os("LIFTER_LIST_ZEXT").is_some() { eprintln!("zext fn 0x{a:x} {} states {} nonzero", st.len(), st.values().filter(|&&m| m != 0).count()); }
        for (ip, m) in st { if m != 0 { all.insert(ip, m); } }
    }
    all
}
/// The instruction writes rax (or a part of it), or may: a call, anything that is no plain instruction
fn info_rax(i: &Instruction) -> bool {
    if !matches!(i.flow_control(), FlowControl::Next) { return true; }
    let mut info = InstructionInfoFactory::new();
    info.info(i).used_registers().iter().any(|u| u.register().full_register() == Register::RAX && !matches!(u.access(), OpAccess::Read | OpAccess::CondRead | OpAccess::NoMemAccess))
}
fn gpr(r: Register) -> usize {
    r.full_register().number()
}
fn high8(r: Register) -> bool {
    matches!(r, Register::AH | Register::CH | Register::DH | Register::BH)
}
thread_local! {
    /// Set when rreg or wreg is handed an operand that is not a register: an emitter that forgot an instruction's
    /// memory form (`pextrw $0, %xmm6, m16` once wrote AL). insn() then makes the instruction a stop.
    static NOT_A_REGISTER: std::cell::Cell<bool> = const { std::cell::Cell::new(false) };
}
fn rreg(r: Register) -> String {
    if r == Register::None { NOT_A_REGISTER.with(|b| b.set(true)); }
    let n = gpr(r);
    match r.size() {
        8 => format!("R[{n}]"),
        4 => format!("(u32)R[{n}]"),
        2 => format!("(u16)R[{n}]"),
        _ if high8(r) => format!("(u8)(R[{n}]>>8)"),
        _ => format!("(u8)R[{n}]"),
    }
}
fn wreg(r: Register, v: &str) -> String {
    if r == Register::None { NOT_A_REGISTER.with(|b| b.set(true)); }
    let n = gpr(r);
    match r.size() {
        8 => format!("R[{n}]=(u64)({v});"),
        4 => format!("R[{n}]=(u32)({v});"),
        2 => format!("R[{n}]=(R[{n}]&~0xFFFFull)|(u16)({v});"),
        _ if high8(r) => format!("R[{n}]=(R[{n}]&~0xFF00ull)|((u64)(u8)({v})<<8);"),
        _ => format!("R[{n}]=(R[{n}]&~0xFFull)|(u8)({v});"),
    }
}
/// The address of the memory operand of a 32-bit instruction, as a 32-bit number: the sum wraps at 4 GiB
/// whatever the registers' upper halves hold. FS and GS add the thread's segment bases.
fn ea32(i: &Instruction) -> String {
    let (b, x, d) = (i.memory_base(), i.memory_index(), i.memory_displacement64());
    let a16 = b.size() == 2 || x.size() == 2; // 16-bit addressing (prefix 67h): the sum wraps at 64 KiB
    // (a DOS app's LEA: an offset, no segment's base, whatever DS-based code adds to its memory operands)
    let seg = if DOS.with(|d| d.get()) { if i.mnemonic() == Mnemonic::Lea { "" } else { dos_seg(i) } } else { match i.segment_prefix() {
        Register::FS => "c->fs_base",
        Register::GS => "c->gs_base",
        _ => "",
    } };
    let mut s = String::new();
    if b != Register::None {
        write!(s, "R[{}]", gpr(b)).unwrap();
    }
    if x != Register::None {
        write!(s, "{}R[{}]*{}", if s.is_empty() { "" } else { "+" }, gpr(x), i.memory_index_scale()).unwrap();
    }
    if s.is_empty() && seg.is_empty() && PATCH.with(|p| p.get())[0] == 0 {
        return format!("(0x{d:x}ull)");
    }
    let off = if a16 { i64::from(d as u16 as i16) } else { i64::from(d as u32 as i32) };
    let [pd, pds, ..] = PATCH.with(|p| p.get());
    if pd != 0 {
        write!(s, "{}{}", if s.is_empty() { "" } else { "+" }, patched_field(pd, pds, 32)).unwrap();
    } else if off != 0 || s.is_empty() {
        write!(s, "{}0x{:x}", if off < 0 { "-" } else if s.is_empty() { "" } else { "+" }, off.unsigned_abs()).unwrap();
    }
    if a16 {
        s = format!("(u16)({s})");
    }
    if !seg.is_empty() {
        write!(s, " + {seg}").unwrap();   // (spaced: `0x4e+c->fs_base` would be one number token to C, an exponent)
    }
    format!("((u32)({s}))")
}
fn ea(i: &Instruction) -> String {
    ea_(i, true)
}
/// The address of a memory operand, for an access (`w`: each 64-bit term in EA(), which a wasm32 build without a guest
/// MMU makes 32 bits, the width the access keeps: the sum wraps the same, and V8 then does it in 32-bit registers, no
/// zero extension before each load) or for its value (lea: all 64 bits).
fn ea_(i: &Instruction, w: bool) -> String {
    if is32(i) {
        return ea32(i);
    }
    if i.is_ip_rel_memory_operand() {
        return format!("0x{:x}ull", i.ip_rel_memory_address());
    }
    let mut s = String::new();
    let a32 = i.memory_base().size() == 4 || i.memory_index().size() == 4;
    // which operands: LIFTER_EA32=0 none, 1 all, default those with an index register (base+index*scale: CoreMark's
    // matrix loops, +3% in the guest; every operand loses as much in core_bench_state's switch, Doom neutral)
    let w = w && !a32 && match std::env::var("LIFTER_EA32").as_deref() { Ok("0") => false, Ok("1") => true, _ => i.memory_index() != Register::None };
    let t = |r: &str| if w { format!("EA({r})") } else { r.to_string() };
    if i.memory_base() != Register::None {
        s.push_str(&t(&format!("R[{}]", gpr(i.memory_base()))));
    }
    if i.memory_index() != Register::None {
        write!(s, "{}{}*{}", if s.is_empty() { "" } else { "+" }, t(&format!("R[{}]", gpr(i.memory_index()))), i.memory_index_scale()).unwrap();
    }
    let d = i.memory_displacement64();
    // 32-bit addressing (prefix 67h: `movzbl -0x1(%edi),%eax`, ART's string compare): the sum wraps at 4 GiB, the
    // displacement a 32-bit number (iced gives it zero-extended), the registers' upper halves not part of it
    if a32 {
        if d != 0 || s.is_empty() {
            write!(s, "{}0x{:x}u", if s.is_empty() { "" } else { "+" }, d as u32).unwrap();
        }
        s = format!("(u64)(u32)({s})");
    } else if d != 0 || s.is_empty() {
        write!(s, "{}{}", if s.is_empty() { "" } else { "+" }, t(&format!("0x{:x}ull", d))).unwrap();
    }
    if i.segment_prefix() == Register::GS {
        s.push_str("+c->gs_base");
    }
    if i.segment_prefix() == Register::FS {
        s.push_str("+c->fs_base"); // a Linux thread's pointer (thread-local storage, the stack protector's canary)
    }
    format!("({s})")
}
fn is_imm(k: OpKind) -> bool {
    !matches!(k, OpKind::Register | OpKind::Memory)
}
/// Size in bytes of integer operand `n`.
fn opsize(i: &Instruction, n: u32) -> usize {
    match i.op_kind(n) {
        OpKind::Register => i.op_register(n).size(),
        OpKind::Memory => i.memory_size().size(),
        _ => opsize(i, 0),
    }
}
fn rd(i: &Instruction, n: u32) -> String {
    match i.op_kind(n) {
        OpKind::Register => rreg(i.op_register(n)),
        OpKind::Memory => format!("M{}({})", opsize(i, n) * 8, ea(i)),
        _ => {
            let [_, _, pi, pis] = PATCH.with(|p| p.get());
            if pi != 0 { let b = opsize(i, 0) * 8; format!("(u{b})({})", patched_field(pi, pis, b)) } else { format!("(u{})0x{:x}ull", opsize(i, 0) * 8, i.immediate(n)) }
        }
    }
}
fn wr(i: &Instruction, n: u32, v: &str) -> String {
    match i.op_kind(n) {
        OpKind::Register => wreg(i.op_register(n), v),
        _ => format!("M{}({})=({});", opsize(i, n) * 8, ea(i), v),
    }
}
fn xmm(i: &Instruction, n: u32) -> String {
    match i.op_kind(n) {
        OpKind::Register => format!("X[{}]", i.op_register(n).number()),
        _ => format!("MV({})", ea(i)),
    }
}
fn cond(cc: ConditionCode) -> &'static str {
    match cc {
        ConditionCode::o => "f.of",
        ConditionCode::no => "!f.of",
        ConditionCode::b => "f.cf",
        ConditionCode::ae => "!f.cf",
        ConditionCode::e => "f.zf",
        ConditionCode::ne => "!f.zf",
        ConditionCode::be => "(f.cf|f.zf)",
        ConditionCode::a => "!(f.cf|f.zf)",
        ConditionCode::s => "f.sf",
        ConditionCode::ns => "!f.sf",
        ConditionCode::p => "f.pf",
        ConditionCode::np => "!f.pf",
        ConditionCode::l => "(f.sf!=f.of)",
        ConditionCode::ge => "(f.sf==f.of)",
        ConditionCode::le => "(f.zf|(f.sf!=f.of))",
        ConditionCode::g => "!(f.zf|(f.sf!=f.of))",
        ConditionCode::None => "1",
    }
}

/// MMX: eight 64-bit registers of their own (c->mm[], rt/cpu.h). On a real CPU they are the x87 registers' mantissas;
/// here they are apart from them, which code that keeps to the rule (EMMS between MMX and x87 code) cannot tell.
/// Each operation is the SSE2 one on the low half of a vector, where the two agree; the unpacks of the high halves
/// and the packs are arranged so that they do. None: not an MMX instruction.
fn mmx(i: &Instruction) -> Option<String> {
    use Mnemonic as M;
    let m = i.mnemonic();
    let is_mm = |n: u32| n < i.op_count() && i.op_kind(n) == OpKind::Register && i.op_register(n).is_mm();
    if !(0..i.op_count()).any(is_mm) && !matches!(m, M::Emms | M::Femms) { return None; }
    if i.encoding() == iced_x86::EncodingKind::D3NOW { return None; }   // 3DNow!: not reported by the virtual CPU
    let reg = |n: u32| i.op_register(n).number();
    // an operand as 64 bits: an MMX or XMM register's (low) bits, memory, or a general register
    let src = |n: u32| -> String {
        match i.op_kind(n) {
            OpKind::Register if i.op_register(n).is_mm() => format!("c->mm[{}]", reg(n)),
            OpKind::Register if i.op_register(n).is_xmm() => format!("X[{}].q[0]", reg(n)),
            OpKind::Register => format!("(u64){}", rreg(i.op_register(n))),
            OpKind::Memory => format!("M64({})", ea(i)),
            _ => format!("{}ull", i.immediate(n)),
        }
    };
    let d = if i.op_count() > 0 && is_mm(0) { reg(0) } else { 0 };
    // d = f(d, s) on vectors whose low halves are the MMX registers
    let vop = |e: &str| format!("{{V a=vfrom64(c->mm[{d}]),s=vfrom64({});V r={e};c->mm[{d}]=r.q[0];}}", src(1));
    let lanes = |fld: &str, op: &str| vop(&format!("({{V t;t.{fld}=a.{fld}{op}s.{fld};t;}})"));
    let cmp = |fld: &str, op: &str| vop(&format!("({{V t;t.{fld}=(typeof(t.{fld}))(a.{fld}{op}s.{fld});t;}})"));
    let named = |f: &str| vop(&format!("{f}(a,s)"));
    let high = |f: &str| vop(&format!("{f}(vfrom64(a.q[0]>>32),vfrom64(s.q[0]>>32))"));
    let pack = |f: &str| vop(&format!("{f}(punpcklqdq(a,s),vzero())"));
    let shift = |f: &str| {
        let n = if is_imm(i.op_kind(1)) { format!("{}", i.immediate(1)) } else { src(1) };
        format!("{{V r={f}(vfrom64(c->mm[{d}]),{n});c->mm[{d}]=r.q[0];}}")
    };
    Some(match m {
        M::Emms | M::Femms => String::new(),
        M::Movd => if is_mm(0) { format!("c->mm[{d}]=(u32)({});", if i.op_kind(1) == OpKind::Memory { format!("M32({})", ea(i)) } else { rreg(i.op_register(1)) }) }
            else if i.op_kind(0) == OpKind::Memory { format!("M32({})=(u32)c->mm[{}];", ea(i), reg(1)) }
            else { wreg(i.op_register(0), &format!("(u32)c->mm[{}]", reg(1))) },
        M::Movq | M::Movntq => if is_mm(0) { format!("c->mm[{d}]={};", src(1)) }
            else if i.op_kind(0) == OpKind::Memory { format!("M64({})=c->mm[{}];", ea(i), reg(1)) }
            else if i.op_register(0).is_xmm() { format!("X[{}]=vfrom64(c->mm[{}]);", reg(0), reg(1)) }
            else { wreg(i.op_register(0), &format!("c->mm[{}]", reg(1))) },
        M::Movq2dq => format!("X[{}]=vfrom64(c->mm[{}]);", reg(0), reg(1)),
        M::Movdq2q => format!("c->mm[{d}]=X[{}].q[0];", reg(1)),
        M::Pxor => format!("c->mm[{d}]^={};", src(1)),
        M::Pand => format!("c->mm[{d}]&={};", src(1)),
        M::Por => format!("c->mm[{d}]|={};", src(1)),
        M::Pandn => format!("c->mm[{d}]=~c->mm[{d}]&{};", src(1)),
        M::Paddb => lanes("b", "+"), M::Paddw => lanes("w", "+"), M::Paddd => lanes("d", "+"), M::Paddq => lanes("q", "+"),
        M::Psubb => lanes("b", "-"), M::Psubw => lanes("w", "-"), M::Psubd => lanes("d", "-"), M::Psubq => lanes("q", "-"),
        M::Pmullw => lanes("w", "*"),
        M::Pcmpeqb => cmp("b", "=="), M::Pcmpeqw => cmp("w", "=="), M::Pcmpeqd => cmp("d", "=="),
        M::Pcmpgtb => cmp("sb", ">"), M::Pcmpgtw => cmp("sw", ">"), M::Pcmpgtd => cmp("sd", ">"),
        M::Paddsb | M::Paddsw | M::Paddusb | M::Paddusw | M::Psubsb | M::Psubsw | M::Psubusb | M::Psubusw | M::Pmulhw | M::Pmulhuw
        | M::Pmaddwd | M::Pminub | M::Pmaxub | M::Pminsw | M::Pmaxsw | M::Pavgb | M::Pavgw | M::Psadbw | M::Pmuludq => named(&format!("{m:?}").to_lowercase()),
        M::Punpcklbw | M::Punpcklwd | M::Punpckldq => named(&format!("{m:?}").to_lowercase()),
        M::Punpckhbw => high("punpcklbw"), M::Punpckhwd => high("punpcklwd"), M::Punpckhdq => high("punpckldq"),
        M::Packsswb | M::Packssdw | M::Packuswb => pack(&format!("{m:?}").to_lowercase()),
        M::Psllw | M::Pslld | M::Psllq | M::Psrlw | M::Psrld | M::Psrlq | M::Psraw | M::Psrad => shift(&format!("{m:?}").to_lowercase()),
        M::Pshufw => {
            let k = i.immediate(2);
            let parts: Vec<String> = (0..4).map(|j| format!("(((s>>{})&0xFFFFull)<<{})", 16 * ((k >> (2 * j)) & 3), 16 * j)).collect();
            format!("{{u64 s={};c->mm[{d}]={};}}", src(1), parts.join("|"))
        }
        M::Pinsrw => {
            let k = 16 * (i.immediate(2) & 3);
            let v = if i.op_kind(1) == OpKind::Memory { format!("M16({})", ea(i)) } else { rreg(i.op_register(1)) };
            format!("c->mm[{d}]=(c->mm[{d}]&~(0xFFFFull<<{k}))|((u64)(u16)({v})<<{k});")
        }
        M::Pextrw => wreg(i.op_register(0), &format!("(u32)(u16)(c->mm[{}]>>{})", reg(1), 16 * (i.immediate(2) & 3))),
        M::Pmovmskb => wreg(i.op_register(0), &format!("pmovmskb(vfrom64(c->mm[{}]))&0xFF", reg(1))),
        M::Cvtpi2ps => format!("{{u64 s={};X[{x}].ps[0]=(float)(s32)s;X[{x}].ps[1]=(float)(s32)(s>>32);}}", src(1), x = reg(0)),
        M::Cvttps2pi | M::Cvtps2pi => {
            let s = if i.op_kind(1) == OpKind::Memory { format!("vfrom64(M64({}))", ea(i)) } else { format!("X[{}]", reg(1)) };
            let (l, r) = if m == M::Cvtps2pi { ("__builtin_rintf(", ")") } else { ("", "") };
            format!("{{V v={s};c->mm[{d}]=(u64)(u32)cvt_f2i32({l}v.ps[0]{r})|((u64)(u32)cvt_f2i32({l}v.ps[1]{r})<<32);}}")
        }
        _ => return Some(String::from("\u{1}")),   // not lifted: the caller counts it
    })
}

impl Emit<'_> {
    /// A condition: from the last flag-setting instruction's operands where it can (Lazy), else from the flags
    fn cond_of(&self, cc: ConditionCode) -> String {
        self.lazy.and_then(|l| l.cond(cc)).unwrap_or_else(|| cond(cc).to_string())
    }
    /// An integer instruction of 8 to 64 bits on registers, memory and immediates, outside a machine's image (whose
    /// memory reads go through its MMU, and whose flags may be taken at an interrupt) and a DOS program's patched code
    fn lazy_ok(&self, i: &Instruction) -> bool {
        !self.img.machine && PATCH.with(|p| p.get()) == [0; 4] && i.op_count() >= 1
            && (0..i.op_count()).all(|n| match i.op_kind(n) { OpKind::Register => i.op_register(n).is_gpr(), OpKind::Memory => true, k => is_imm(k) })
            && matches!(opsize(i, 0), 1 | 2 | 4 | 8)
    }
    fn insn(&mut self, i: &Instruction, f: &Func, entries: &BTreeSet<u64>, entry: u64) -> String {
        NOT_A_REGISTER.with(|b| b.set(false));
        let s = self.insn_emit(i, f, entries, entry);
        if NOT_A_REGISTER.with(|b| b.get()) { self.not_lifted(i) } else { s }
    }
    fn insn_emit(&mut self, i: &Instruction, f: &Func, entries: &BTreeSet<u64>, entry: u64) -> String {
        use Mnemonic as M;
        let m = i.mnemonic();
        if let Some(s) = mmx(i) {
            return if s == "\u{1}" { self.not_lifted(i) } else { s };
        }
        if is32(i) {
            if let Some(s) = self.insn32(i, f, entries, entry) {
                // a DOS program's call: the flags are the callee's (its `ret` left them in c->eflags)
                // (and the callee's start with the caller's)
                if self.img.dos && m == M::Call && (s.contains("rt_call(") || s.contains("dos_call_far(") || s.contains(");f_")) {
                    return if s.ends_with("return;") { format!("c->eflags=eflags_get(c,&f);{s}") } else { format!("c->eflags=eflags_get(c,&f);{s}eflags_set(c,&f,c->eflags);") };
                }
                return s;
            }
        }
        if self.img.machine {
            if let Some(s) = self.machine_insn(i) {
                return s;
            }
        }
        if !is32(i) {
            if let Some(s) = self.foreign64(i) {
                return s;
            }
        }
        if i.encoding() != iced_x86::EncodingKind::Legacy && i.encoding() != iced_x86::EncodingKind::D3NOW {
            if let Some(s) = avx::avx(i) {
                return s;
            }
            self.avx += 1;
            *self.unimpl.entry(format!("{:?}", i.code())).or_default() += 1;
            return format!("rt_unimpl(0x{:x}ull); /* AVX or later */", i.ip());
        }
        let bits = if i.op_count() > 0 && matches!(i.op_kind(0), OpKind::Register | OpKind::Memory) && !i.op0_register().is_xmm() { opsize(i, 0) * 8 } else { 64 };
        let (cut, flags_in) = (self.cut, self.flags_in);
        let goto = |t: u64| -> String {
            if f.insns.contains_key(&t) && f.leaders.contains(&t) && (t == entry || !cut.contains(&t)) {
                format!("goto L_{t:x};")
            } else if entries.contains(&t) {
                tail_jump(t, false, flags_in.contains(&t))
            } else {
                format!("rt_call(c,0x{t:x}ull);return;") // no lifted code there: the runtime reports it if reached
            }
        };
        let xr = |n: u32| i.op_kind(n) == OpKind::Register && i.op_register(n).is_xmm();
        // scalar float source: an xmm register's low element or memory
        let fsrc = |n: u32, t: &str| -> String {
            if xr(n) {
                format!("X[{}].{}[0]", i.op_register(n).number(), if t == "f64" { "pd" } else { "ps" })
            } else {
                format!("M{}({})", if t == "f64" { "F64" } else { "F32" }, ea(i))
            }
        };
        if let Some(s) = extra(i, self.img.elf, self.img.machine) {
            return s;
        }
        let simple_v: Option<(&str, &str)> = match m {
            M::Pxor | M::Xorps | M::Xorpd => Some(("q", "^")),
            M::Pand | M::Andps | M::Andpd => Some(("q", "&")),
            M::Por | M::Orps | M::Orpd => Some(("q", "|")),
            M::Paddb => Some(("b", "+")),
            M::Paddw => Some(("w", "+")),
            M::Paddd => Some(("d", "+")),
            M::Paddq => Some(("q", "+")),
            M::Psubb => Some(("b", "-")),
            M::Psubw => Some(("w", "-")),
            M::Psubd => Some(("d", "-")),
            M::Psubq => Some(("q", "-")),
            M::Pmullw => Some(("w", "*")),
            M::Addps => Some(("ps", "+")),
            M::Subps => Some(("ps", "-")),
            M::Mulps => Some(("ps", "*")),
            M::Divps => Some(("ps", "/")),
            M::Addpd => Some(("pd", "+")),
            M::Subpd => Some(("pd", "-")),
            M::Mulpd => Some(("pd", "*")),
            M::Divpd => Some(("pd", "/")),
            _ => None,
        };
        if let Some((fld, op)) = simple_v {
            return format!("{{V s={};X[{d}].{fld}=X[{d}].{fld}{op}s.{fld};}}", xmm(i, 1), d = i.op0_register().number());
        }
        let cmp_v: Option<(&str, &str, &str)> = match m {
            M::Pcmpeqb => Some(("b", "b", "==")),
            M::Pcmpeqw => Some(("w", "w", "==")),
            M::Pcmpeqd => Some(("d", "d", "==")),
            M::Pcmpgtb => Some(("sb", "sb", ">")),
            M::Pcmpgtw => Some(("sw", "sw", ">")),
            M::Pcmpgtd => Some(("sd", "sd", ">")),
            _ => None,
        };
        if let Some((dst, fld, op)) = cmp_v {
            return format!("{{V s={};X[{d}].{dst}=(typeof(s.{dst}))(X[{d}].{fld}{op}s.{fld});}}", xmm(i, 1), d = i.op0_register().number());
        }
        let fn_v = match m {
            M::Punpcklbw => "punpcklbw",
            M::Punpcklwd => "punpcklwd",
            M::Punpckldq | M::Unpcklps => "punpckldq",
            M::Punpcklqdq | M::Unpcklpd | M::Movlhps => "punpcklqdq",
            M::Punpckhbw => "punpckhbw",
            M::Punpckhwd => "punpckhwd",
            M::Punpckhdq | M::Unpckhps => "punpckhdq",
            M::Punpckhqdq | M::Unpckhpd => "punpckhqdq",
            M::Pmuludq => "pmuludq",
            M::Packuswb => "packuswb",
            _ => "",
        };
        if !fn_v.is_empty() {
            return format!("X[{d}]={fn_v}(X[{d}],{});", xmm(i, 1), d = i.op0_register().number());
        }
        let shift_v = match m {
            M::Psllw => "psllw",
            M::Pslld => "pslld",
            M::Psllq => "psllq",
            M::Psrlw => "psrlw",
            M::Psrld => "psrld",
            M::Psrlq => "psrlq",
            M::Psraw => "psraw",
            M::Psrad => "psrad",
            M::Pslldq => "pslldq",
            M::Psrldq => "psrldq",
            _ => "",
        };
        if !shift_v.is_empty() {
            let n = if is_imm(i.op_kind(1)) { format!("{}", i.immediate(1)) } else { format!("({}).q[0]", xmm(i, 1)) };
            return format!("X[{d}]={shift_v}(X[{d}],{n});", d = i.op0_register().number());
        }
        let scalar_f: Option<(&str, &str)> = match m {
            M::Addsd => Some(("f64", "+")),
            M::Subsd => Some(("f64", "-")),
            M::Mulsd => Some(("f64", "*")),
            M::Divsd => Some(("f64", "/")),
            M::Addss => Some(("f32", "+")),
            M::Subss => Some(("f32", "-")),
            M::Mulss => Some(("f32", "*")),
            M::Divss => Some(("f32", "/")),
            _ => None,
        };
        if let Some((t, op)) = scalar_f {
            let fld = if t == "f64" { "pd" } else { "ps" };
            return format!("X[{d}].{fld}[0]=X[{d}].{fld}[0]{op}{};", fsrc(1, t), d = i.op0_register().number());
        }
        match m {
            M::Nop | M::Endbr64 | M::Pause => String::new(),
            // (LIFTER_ZEXT: a 32-bit copy of a register whose upper half is known zero copies all of it, no mask: a
            // switch on the copy stays a switch on the phi of the guest's values, which LLVM's DFA jump threading needs)
            M::Mov if i.op_kind(0) == OpKind::Register && i.op_kind(1) == OpKind::Register && i.op0_register().size() == 4 && i.op_register(1).size() == 4
                && i.op_register(1).full_register().is_gpr64() && ZEXT.get().and_then(|z| z.get(&i.ip())).is_some_and(|m| m >> gpr(i.op_register(1)) & 1 != 0) =>
                format!("R[{}]=R[{}];", gpr(i.op0_register()), gpr(i.op_register(1))),
            M::Mov => wr(i, 0, &rd(i, 1)),
            M::Movzx => wr(i, 0, &rd(i, 1)),
            M::Movsx | M::Movsxd => wr(i, 0, &format!("(s{})(s{}){}", bits, opsize(i, 1) * 8, rd(i, 1))),
            M::Lea => wr(i, 0, &ea_(i, false)),
            M::Add | M::Sub | M::Cmp if self.lazy_ok(i) => {
                // the operands in locals, read once; a condition after it compares them (Lazy)
                let ip = i.ip();
                let (op, kind) = if m == M::Add { ("add", LazyKind::Add) } else { ("sub", LazyKind::Sub) };
                let mut s = format!("u{bits} za_{ip:x}={},zb_{ip:x}={};", rd(i, 0), rd(i, 1));
                if kind == LazyKind::Add { write!(s, "u{bits} zr_{ip:x}=(u{bits})(za_{ip:x}+zb_{ip:x});").unwrap(); }
                let e = format!("{op}{bits}(&f,za_{ip:x},zb_{ip:x},0)");
                s.push_str(&if m == M::Cmp { format!("(void){e};") } else { wr(i, 0, &e) });
                self.lazy = Some(Lazy { kind, bits, ip });
                s
            }
            M::And | M::Or | M::Xor | M::Test if self.lazy_ok(i) => {
                let ip = i.ip();
                let op = match m { M::Or => "|", M::Xor => "^", _ => "&" };
                let mut s = format!("u{bits} zr_{ip:x}=(u{bits})({}{op}{});", rd(i, 0), rd(i, 1));
                let e = format!("logic{bits}(&f,zr_{ip:x})");
                s.push_str(&if m == M::Test { format!("(void){e};") } else { wr(i, 0, &e) });
                self.lazy = Some(Lazy { kind: LazyKind::Logic, bits, ip });
                s
            }
            M::Inc | M::Dec if self.lazy_ok(i) => {
                let ip = i.ip();
                let (op, d) = if m == M::Inc { ("inc", "+") } else { ("dec", "-") };
                let s = format!("u{bits} za_{ip:x}={};u{bits} zr_{ip:x}=(u{bits})(za_{ip:x}{d}1);{}", rd(i, 0), wr(i, 0, &format!("{op}{bits}(&f,za_{ip:x})")));
                self.lazy = Some(Lazy { kind: LazyKind::IncDec, bits, ip });
                s
            }
            M::Add | M::Sub | M::Adc | M::Sbb | M::Cmp => {
                let (op, ci) = match m {
                    M::Add => ("add", "0"),
                    M::Adc => ("add", "f.cf"),
                    M::Sbb => ("sub", "f.cf"),
                    _ => ("sub", "0"),
                };
                let e = format!("{op}{bits}(&f,{},{},{ci})", rd(i, 0), rd(i, 1));
                if m == M::Cmp { format!("(void){e};") } else { wr(i, 0, &e) }
            }
            M::And | M::Or | M::Xor | M::Test => {
                let op = match m {
                    M::Or => "|",
                    M::Xor => "^",
                    _ => "&",
                };
                let e = format!("logic{bits}(&f,{}{op}{})", rd(i, 0), rd(i, 1));
                if m == M::Test { format!("(void){e};") } else { wr(i, 0, &e) }
            }
            M::Not => wr(i, 0, &format!("~{}", rd(i, 0))),
            M::Neg => wr(i, 0, &format!("neg{bits}(&f,{})", rd(i, 0))),
            M::Inc => wr(i, 0, &format!("inc{bits}(&f,{})", rd(i, 0))),
            M::Dec => wr(i, 0, &format!("dec{bits}(&f,{})", rd(i, 0))),
            M::Shl | M::Shr | M::Sar | M::Rol | M::Ror => {
                let op = format!("{m:?}").to_lowercase();
                let n = if i.op_count() == 1 { "1".to_string() } else { format!("(u8){}", rd(i, 1).replace(&format!("(u{bits})"), "")) };
                wr(i, 0, &format!("{op}{bits}(&f,{},{n})", rd(i, 0)))
            }
            M::Imul if i.op_count() >= 2 => {
                let (a, b) = if i.op_count() == 3 { (rd(i, 1), rd(i, 2)) } else { (rd(i, 0), rd(i, 1)) };
                wr(i, 0, &format!("imul{bits}(&f,{a},{b})"))
            }
            M::Mul if bits == 64 => format!("mul64x(c,&f,{});", rd(i, 0)),
            M::Mul if bits == 32 => format!("{{u64 p=(u64)(u32)R[0]*{};R[0]=(u32)p;R[2]=p>>32;f.cf=f.of=R[2]!=0;}}", rd(i, 0)),
            M::Imul if bits == 64 => format!("imul64x(c,&f,{});", rd(i, 0)),
            M::Div if bits == 64 => format!("div64x(c,{},0x{:x}ull);", rd(i, 0), i.ip()),
            M::Div if bits == 32 => format!("{{u64 n=(R[2]<<32)|(u32)R[0];u32 d={};if((u32)R[2]>=d)rt_trap(0x{:x});R[0]=(u32)(n/d);R[2]=(u32)(n%d);}}", rd(i, 0), i.ip()),
            M::Idiv if bits == 64 => format!("idiv64x(c,(s64){},0x{:x}ull);", rd(i, 0), i.ip()),
            M::Idiv if bits == 32 => format!("{{s64 n=(s64)((R[2]<<32)|(u32)R[0]),q;s32 d=(s32){};if(!d||(d==-1&&n==(s64)(1ull<<63))||(q=n/d)!=(s32)q)rt_trap(0x{:x});R[0]=(u32)q;R[2]=(u32)(n%d);}}", rd(i, 0), i.ip()),
            M::Cdq => "R[2]=(u32)((s32)R[0]>>31);".into(),
            M::Cqo => "R[2]=(u64)((s64)R[0]>>63);".into(),
            M::Cdqe => "R[0]=(u64)(s64)(s32)R[0];".into(),
            M::Cwde => "R[0]=(u32)(s32)(s16)R[0];".into(),
            M::Xchg => format!("{{u{bits} t={};{}{}}}", rd(i, 0), wr(i, 0, &rd(i, 1)), wr(i, 1, "t")),
            M::Push => format!("{{u64 t={};PUSH64(t);}}", if is_imm(i.op_kind(0)) { format!("0x{:x}ull", i.immediate(0)) } else { rd(i, 0) }),
            M::Pop => format!("{{u64 t=POP64();{}}}", wr(i, 0, "t")),
            M::Call if self.img.machine => {
                // a machine's image: a callee that comes back on another stack, from another return address than this
                // call's, is a task switch the runtime did not see (one that moved the stack on purpose, as Linux's
                // error_entry, returned through this call's own address)
                let call = if i.op_kind(0) == OpKind::NearBranch64 && entries.contains(&i.near_branch_target()) { format!("f_{:x}(c);", i.near_branch_target()) }
                    else if i.op_kind(0) == OpKind::NearBranch64 { format!("rt_call(c,0x{:x}ull);", i.near_branch_target()) } else { "rt_call(c,t);".into() };
                let target = if i.op_kind(0) == OpKind::NearBranch64 { String::new() } else { format!("u64 t={};", rd(i, 0)) };
                format!("{{{target}u64 sp_=R[RSP];PUSH64(0x{:x}ull);{call}if(__builtin_expect(R[RSP]!=sp_,0))rt_check_return(c,0x{:x}ull,0x{:x}ull,sp_);}}", i.next_ip(), i.ip(), i.next_ip())
            }
            M::Call if i.op_kind(0) == OpKind::NearBranch64 && entries.contains(&i.near_branch_target()) => format!("PUSH64(0x{:x}ull);f_{:x}(c);", i.next_ip(), i.near_branch_target()),
            M::Call if i.op_kind(0) == OpKind::NearBranch64 => format!("PUSH64(0x{:x}ull);rt_call(c,0x{:x}ull);", i.next_ip(), i.near_branch_target()),
            // a call through an import slot the lifter bound to a function of another image lifted with this one: that
            // function, called by name while the slot still holds its address (the runtime wrote it at load); the
            // runtime's search of every lifted function by address, rt_dispatch, is left for a slot the app changed (LF6)
            M::Call if i.is_ip_rel_memory_operand() && self.bound.get(&i.ip_rel_memory_address()).is_some_and(|t| entries.contains(t)) => {
                let t = self.bound[&i.ip_rel_memory_address()];
                format!("{{u64 t={};PUSH64(0x{:x}ull);if(__builtin_expect(t==0x{t:x}ull,1))f_{t:x}(c);else rt_call(c,t);}}", rd(i, 0), i.next_ip())
            }
            M::Call => format!("{{u64 t={};PUSH64(0x{:x}ull);{}}}", rd(i, 0), i.next_ip(), if ic_on() && self.img.elf && !self.img.machine && !self.img.dos { "IC_CALL(c,t);" } else { "rt_call(c,t);" }),
            M::Ret => format!("R[RSP]+={};return;", 8 + if i.op_count() == 1 { i.immediate(0) } else { 0 }),
            M::Jmp if i.op_kind(0) == OpKind::NearBranch64 => goto(i.near_branch_target()),
            M::Jrcxz => format!("if(!R[RCX]){{{}}}", goto(i.near_branch_target())),
            M::Jecxz if bits == 64 || i.op_kind(0) == OpKind::NearBranch64 => format!("if(!(u32)R[RCX]){{{}}}", goto(i.near_branch_target())),
            M::Jmp => {
                let mut s = format!("{{u64 t={};", rd(i, 0));
                if i.op_kind(0) == OpKind::Register && !f.tables.contains_key(&i.ip()) {
                    self.unresolved += 1;
                    write!(s, "/*unresolved jmp at 0x{:x}*/", i.ip()).unwrap();
                    // LIFTER_LIST_JMP: each one, with the instructions before it (how a switch not recognised is found)
                    if std::env::var_os("LIFTER_LIST_JMP").is_some() {
                        let before: Vec<String> = f.insns.range(..i.ip()).rev().take(6).map(|(a, j)| format!("{a:x} {j}")).collect();
                        eprintln!("jmp reg at 0x{:x}: {}", i.ip(), before.into_iter().rev().collect::<Vec<_>>().join("; "));
                    }
                }
                if let Some(ts) = f.tables.get(&i.ip()) {
                    // `jmp [idx*8+table]` with the table in read-only memory: a switch on the index first, which clang
                    // makes a br_table (the switch on the target below is a tree of compares on 64-bit addresses);
                    // an index past the cases falls to the load
                    if index_switch() && !self.img.machine && self.img.elf && i.op_kind(0) == OpKind::Memory && i.memory_base() == Register::None
                        && i.memory_index() != Register::None && i.memory_index().size() == 8 && i.memory_index_scale() == 8 && i.memory_segment() == Register::DS {
                        let d = i.memory_displacement64();
                        let set: BTreeSet<u64> = ts.iter().copied().collect();
                        let mut cases = String::new();
                        for k in 0..4096u64 {
                            let a = d + 8 * k;
                            if !in_ro(a, 8) { break; }
                            let Some(b) = self.img.bytes(a).filter(|b| b.len() >= 8) else { break };
                            let t = u64::from_le_bytes(b[..8].try_into().unwrap());
                            if !set.contains(&t) { break; }
                            if f.insns.contains_key(&t) && f.leaders.contains(&t) {
                                write!(cases, "case {k}:goto L_{t:x};").unwrap();
                            } else if entries.contains(&t) {
                                write!(cases, "case {k}:{}", tail_jump(t, false, self.flags_in.contains(&t))).unwrap();
                            } else { break; }
                        }
                        if !cases.is_empty() { s = format!("switch({}){{{cases}}}{s}", rreg(i.memory_index())); }
                    }
                    s.push_str("switch(t){");
                    for t in ts.iter().collect::<BTreeSet<_>>() {
                        if f.insns.contains_key(t) && f.leaders.contains(t) {
                            write!(s, "case 0x{t:x}ull:goto L_{t:x};").unwrap();
                        } else if entries.contains(t) {
                            write!(s, "case 0x{t:x}ull:{}", tail_jump(*t, false, self.flags_in.contains(t))).unwrap();
                        } // else: no instruction starts there, the table was read too far; the runtime reports it if taken
                    }
                    s.push('}');
                }
                // (an import thunk, `jmp [slot]`, to a function of another image lifted with this one: LF6, as a call's)
                if i.is_ip_rel_memory_operand() && !self.img.machine {
                    if let Some(t) = self.bound.get(&i.ip_rel_memory_address()).filter(|t| entries.contains(t)) {
                        write!(s, "if(__builtin_expect(t==0x{t:x}ull,1)){{{}}}", tail_jump(*t, false, self.flags_in.contains(t))).unwrap();
                    }
                }
                s.push_str(if self.img.machine && musttail_indirect() { "{void(*fn_)(Cpu*)=rt_resolve(c,t);__attribute__((musttail)) return fn_(c);}}" } else if ic_on() && self.img.elf && !self.img.dos { "IC_CALL(c,t);return;}" } else { "rt_call(c,t);return;}" });
                s
            }
            _ if i.flow_control() == FlowControl::ConditionalBranch && i.condition_code() != ConditionCode::None => {
                format!("if({}){{{}}}", self.cond_of(i.condition_code()), goto(i.near_branch_target()))
            }
            _ if format!("{m:?}").starts_with("Set") && i.condition_code() != ConditionCode::None => wr(i, 0, &self.cond_of(i.condition_code())),
            _ if format!("{m:?}").starts_with("Cmov") => {
                // a 32-bit cmov clears the upper half even when the condition is false
                format!("{{u{bits} t={}?{}:{};{}}}", self.cond_of(i.condition_code()), rd(i, 1), rd(i, 0), wr(i, 0, "t"))
            }
            M::Int3 | M::Ud2 | M::Hlt => format!("rt_trap(0x{:x}ull);", i.ip()),
            M::Syscall => format!("rt_syscall(c,0x{:x}ull);", i.next_ip()), // a Linux app's way to the system (rt/linux-x64/syscall.c)
            // SSE moves
            // (as one vector type, not the union: clang copies a union with memcpy, and a memcpy of c->x keeps the
            // register in memory in a loop; with `.d` it lives in a wasm local and is stored at the loop's exits)
            M::Movaps | M::Movups | M::Movapd | M::Movupd | M::Movdqa | M::Movdqu => format!("{}.d={}.d;", xmm(i, 0), xmm(i, 1)),
            M::Movd | M::Movq => {
                let b = if m == M::Movq { 64 } else { 32 };
                if xr(0) {
                    let src = if xr(1) { format!("X[{}].q[0]", i.op_register(1).number()) } else if i.op_kind(1) == OpKind::Memory { format!("M{b}({})", ea(i)) } else { rreg(i.op_register(1)) };
                    format!("X[{}]=vfrom64((u{b}){src});", i.op_register(0).number())
                } else {
                    let v = format!("(u{b})X[{}].q[0]", i.op_register(1).number());
                    if i.op_kind(0) == OpKind::Memory { format!("M{b}({})={v};", ea(i)) } else { wreg(i.op_register(0), &v) }
                }
            }
            M::Movsd | M::Movss if i.op_count() == 2 => {
                let (t, fld, mm) = if m == M::Movsd { ("f64", "pd", "MF64") } else { ("f32", "ps", "MF32") };
                let _ = t;
                if xr(0) && xr(1) {
                    format!("X[{}].{fld}[0]=X[{}].{fld}[0];", i.op_register(0).number(), i.op_register(1).number())
                } else if xr(0) {
                    format!("{{V t=vzero();t.{fld}[0]={mm}({});X[{}]=t;}}", ea(i), i.op_register(0).number())
                } else {
                    format!("{mm}({})=X[{}].{fld}[0];", ea(i), i.op_register(1).number())
                }
            }
            M::Pshufd => format!("X[{}]=pshufd({},{});", i.op0_register().number(), xmm(i, 1), i.immediate(2)),
            M::Pshuflw => format!("X[{}]=pshuflw({},{});", i.op0_register().number(), xmm(i, 1), i.immediate(2)),
            M::Pshufhw => format!("X[{}]=pshufhw({},{});", i.op0_register().number(), xmm(i, 1), i.immediate(2)),
            M::Shufps => format!("X[{d}]=shufps(X[{d}],{},{});", xmm(i, 1), i.immediate(2), d = i.op0_register().number()),
            M::Pandn | M::Andnps | M::Andnpd => format!("{{V s={};X[{d}].q=~X[{d}].q&s.q;}}", xmm(i, 1), d = i.op0_register().number()),
            M::Pinsrw => format!("X[{}].w[{}]=(u16){};", i.op0_register().number(), i.immediate(2) & 7, if i.op_kind(1) == OpKind::Memory { format!("M16({})", ea(i)) } else { rreg(i.op_register(1)) }),
            // (SSE4.1 has a memory form, `pextrw $k, %xmm, m16`: GCC stores two bools with it, Stockfish's NNUE flags)
            M::Pextrw if i.op_kind(0) == OpKind::Memory => format!("M16({})=X[{}].w[{}];", ea(i), i.op_register(1).number(), i.immediate(2) & 7),
            M::Pextrw => wreg(i.op_register(0), &format!("(u32)X[{}].w[{}]", i.op_register(1).number(), i.immediate(2) & 7)),
            M::Pmovmskb => wreg(i.op_register(0), &format!("pmovmskb(X[{}])", i.op_register(1).number())),
            M::Cvtsi2sd | M::Cvtsi2ss => {
                let sb = opsize(i, 1) * 8;
                let (t, fld) = if m == M::Cvtsi2sd { ("double", "pd") } else { ("float", "ps") };
                format!("X[{}].{fld}[0]=({t})(s{sb}){};", i.op0_register().number(), rd(i, 1))
            }
            M::Cvtsd2ss => format!("X[{}].ps[0]=(float){};", i.op0_register().number(), fsrc(1, "f64")),
            M::Cvtss2sd => format!("X[{}].pd[0]=(double){};", i.op0_register().number(), fsrc(1, "f32")),
            M::Sqrtsd => format!("X[{}].pd[0]=__builtin_sqrt({});", i.op0_register().number(), fsrc(1, "f64")),
            M::Sqrtss => format!("X[{}].ps[0]=__builtin_sqrtf({});", i.op0_register().number(), fsrc(1, "f32")),
            M::Rsqrtss => format!("X[{}].ps[0]=1.0f/__builtin_sqrtf({});", i.op0_register().number(), fsrc(1, "f32")),
            M::Rcpss => format!("X[{}].ps[0]=1.0f/({});", i.op0_register().number(), fsrc(1, "f32")),
            M::Ucomisd | M::Comisd => format!("fcmp(&f,X[{}].pd[0],{});", i.op0_register().number(), fsrc(1, "f64")),
            M::Ucomiss | M::Comiss => format!("fcmp(&f,X[{}].ps[0],{});", i.op0_register().number(), fsrc(1, "f32")),
            M::Cmpsd if i.op_count() == 3 => format!("X[{d}].q[0]=fpred({},X[{d}].pd[0],{})?~0ull:0;", i.immediate(2), fsrc(1, "f64"), d = i.op0_register().number()),
            M::Cmpss if i.op_count() == 3 => format!("X[{d}].d[0]=fpred({},X[{d}].ps[0],{})?~0u:0;", i.immediate(2), fsrc(1, "f32"), d = i.op0_register().number()),
            _ => self.not_lifted(i),
        }
    }

    /// 64-bit code: an instruction with an operand that is no general, vector or x87 register (the emitters below
    /// number a register without looking at its kind: `mov cr3, rax` would write RBX). In a program, a segment
    /// register reads as the selector the system keeps there and takes a write without effect (the bases are the
    /// runtime's: c->fs_base, c->gs_base). Control, debug, MMX and mask registers, and every such operand in a
    /// machine's image (rt/microvm-x64 will give them their meaning), are not lifted.
    fn foreign64(&mut self, i: &Instruction) -> Option<String> {
        use Mnemonic as M;
        let odd = |r: Register| !(r.is_gpr() || r.is_xmm() || r.is_ymm() || r.is_st());
        let regs: Vec<Register> = (0..i.op_count()).filter(|&n| i.op_kind(n) == OpKind::Register).map(|n| i.op_register(n)).filter(|r| odd(*r)).collect();
        if regs.is_empty() {
            return None;
        }
        if self.img.machine || !regs.iter().all(|r| r.is_segment_register()) {
            return Some(self.not_lifted(i));
        }
        // the selectors of a 64-bit user program: Windows (FS 0x53, the others its data segment) or Linux
        let pe = !self.img.elf && !self.img.ps5;
        let sel = |r: Register| -> u32 {
            match r { Register::CS => 0x33, Register::SS => 0x2B, Register::FS if pe => 0x53, _ if pe => 0x2B, _ => 0 }
        };
        let seg = |n: u32| i.op_kind(n) == OpKind::Register && i.op_register(n).is_segment_register();
        Some(match i.mnemonic() {
            M::Mov if seg(1) => wr(i, 0, &format!("0x{:x}u", sel(i.op_register(1)))),
            M::Mov if seg(0) => format!("(void)({});", rd(i, 1)),
            M::Push if seg(0) => format!("PUSH64(0x{:x}ull);", sel(i.op_register(0))),
            M::Pop if seg(0) => "R[RSP]+=8;".into(),
            _ => self.not_lifted(i),
        })
    }

    /// A machine's image (rt/microvm-x64): the instructions of the system, each a call of the runtime's machine.
    /// None: not one of them (the emitters shared with programs lift it).
    fn machine_insn(&mut self, i: &Instruction) -> Option<String> {
        use Mnemonic as M;
        let (ip, next) = (i.ip(), i.next_ip());
        let reg = |n: u32| i.op_kind(n) == OpKind::Register;
        let ctl = |r: Register| r.is_cr() || r.is_dr();
        let seg_index = |r: Register| match r { Register::ES => 0, Register::CS => 1, Register::SS => 2, Register::DS => 3, Register::FS => 4, _ => 5 };
        let port = || if reg(0) && i.op0_register() == Register::DX || i.op_count() > 1 && reg(1) && i.op_register(1) == Register::DX && i.mnemonic() == M::In { "(u16)R[RDX]".to_string() }
            else { format!("0x{:x}", if i.mnemonic() == M::In { i.immediate(1) } else { i.immediate(0) }) };
        // an immediate the kernel patches at boot (a runtime constant): the value it holds now
        if i.mnemonic() == M::Mov && i.op_count() == 2 && i.op_kind(1) == OpKind::Immediate64 && self.img.patched.contains(&(next - 8)) {
            return Some(wr(i, 0, &format!("M64(0x{:x}ull)", next - 8)));
        }
        if matches!(i.mnemonic(), M::Shr | M::Shl | M::Sar) && i.op_count() == 2 && i.op_kind(1) == OpKind::Immediate8 && self.img.patched.contains(&(next - 1)) {
            let bits = opsize(i, 0) * 8;
            return Some(wr(i, 0, &format!("{}{bits}(&f,{},(u8)M8(0x{:x}ull))", format!("{:?}", i.mnemonic()).to_lowercase(), rd(i, 0), next - 1)));
        }
        // far jumps and calls (to real mode, to another segment): not the machine's
        if i.is_jmp_far() || i.is_jmp_far_indirect() || i.is_call_far() || i.is_call_far_indirect() { return Some(self.not_lifted(i)); }
        Some(match i.mnemonic() {
            M::Cli => "mc_rflags&=~0x200ull;".into(),
            M::Sti => "rt_sti(c);".into(),
            M::Hlt => format!("rt_hlt(c,0x{next:x}ull);"),
            M::Pushfq => "PUSH64(flags_get64(&f));".into(),
            M::Popfq => "flags_set64(c,&f,POP64());".into(),
            M::Iretq => "rt_iret(c);return;".into(),
            M::Sysretq => "rt_sysret(c);return;".into(),
            M::Swapgs => "rt_swapgs(c);".into(),
            M::Wrmsr => "rt_wrmsr(c,ip_);".into(),
            M::Rdmsr => "rt_rdmsr(c,ip_);".into(),
            M::Syscall => format!("rt_syscall_m(c,0x{next:x}ull,&f);"),
            M::Int3 => format!("rt_exc(c,3,0,0x{next:x}ull,0x{next:x}ull);"),
            M::Int => format!("rt_exc(c,0x{:x},0,0x{next:x}ull,0x{next:x}ull);", i.immediate(0) & 0xFF),
            M::Ud2 => format!("rt_exc(c,6,0,0x{ip:x}ull,0x{next:x}ull);"),
            M::Invlpg => format!("rt_invlpg(c,{});", ea(i)),
            M::Lgdt | M::Lidt | M::Sgdt | M::Sidt => format!("rt_{}(c,{});", format!("{:?}", i.mnemonic()).to_lowercase(), ea(i)),
            M::Ltr => format!("rt_ltr(c,(u16){});", rd(i, 0)),
            M::Str => wr(i, 0, "rt_str(c)"),
            M::Lldt => String::new(),
            M::Sldt => wr(i, 0, "0"),
            M::In => wr(i, 0, &format!("rt_in(c,{},{})", port(), i.op_register(0).size())),
            M::Out => format!("rt_out(c,{},{},{});", port(), i.op_register(1).size(), rreg(i.op_register(1))),
            M::Wbinvd | M::Invd | M::Clflush | M::Clflushopt | M::Clwb | M::Clts | M::Verw | M::Monitor | M::Mwait | M::Monitorx | M::Mwaitx | M::Serialize | M::Xsetbv | M::Lfence | M::Mfence | M::Sfence => {
                if matches!(i.mnemonic(), M::Lfence | M::Mfence | M::Sfence) { return None; }
                String::new()
            }
            M::Rdpmc => "R[RAX]=0;R[RDX]=0;".into(),
            M::Fxsave64 | M::Fxsave => format!("fxsave(c,{});", ea(i)),
            // compared and exchanged in two halves under one of the runtime's locks for 16-byte lines (rt/cpu.h X16_LOCK):
            // wasm has no 16-byte atomic, and an app's threads run at once (fixtures/memory64 counts four of them)
            M::Cmpxchg16b => format!("{{u64 x16_={};X16_LOCK(x16_);u64 lo=M64(x16_),hi=M64(x16_+8);f.zf=lo==R[RAX]&&hi==R[RDX];if(f.zf){{MW64(x16_,R[RBX]);MW64(x16_+8,R[RCX]);}}else{{R[RAX]=lo;R[RDX]=hi;}}X16_UNLOCK(x16_);}}", ea(i)),
            M::Fxrstor64 | M::Fxrstor => format!("fxrstor(c,{});", ea(i)),
            M::Rdfsbase => wr(i, 0, "c->fs_base"),
            M::Rdgsbase => wr(i, 0, "c->gs_base"),
            M::Wrfsbase => format!("c->fs_base={};", rd(i, 0)),
            M::Wrgsbase => format!("c->gs_base={};", rd(i, 0)),
            M::Mov if is_switch(self.img, i) => format!("{{u64 v_={};rt_switch(c,v_,0x{next:x}ull);}}", rd(i, 1)),
            M::Mov if reg(0) && ctl(i.op0_register()) => {
                let r = i.op0_register();
                if r.is_cr() { format!("rt_wcr(c,{},{});", r.number(), rd(i, 1)) } else { String::new() }
            }
            M::Mov if reg(1) && ctl(i.op_register(1)) => {
                let r = i.op_register(1);
                wr(i, 0, &if r.is_cr() { format!("rt_rcr(c,{})", r.number()) } else { "0".into() })
            }
            M::Mov if reg(0) && i.op0_register().is_segment_register() => format!("rt_wseg(c,{},(u16){});", seg_index(i.op0_register()), rd(i, 1)),
            M::Mov if reg(1) && i.op_register(1).is_segment_register() => wr(i, 0, &format!("rt_rseg(c,{})", seg_index(i.op_register(1)))),
            _ => return None,
        })
    }

    /// An instruction the lifter has no code for: counted, and a stop if it is ever reached.
    fn not_lifted(&mut self, i: &Instruction) -> String {
        let mut text = String::new();
        IntelFormatter::new().format(i, &mut text);
        if !is32(i) || self.counted.insert(i.ip()) {
            *self.unimpl.entry(format!("{:?}", i.mnemonic())).or_default() += 1;
        }
        format!("rt_unimpl(0x{:x}ull); /* {text} */", i.ip())
    }

    /// 32-bit code: what differs from 64-bit code (4-byte stack slots, the direction flag, FS, addresses that wrap
    /// at 4 GiB) and what only 32-bit apps use. None: the emitters shared with 64-bit code handle it.
    /// 3DNow is not modelled: the virtual CPU of a 32-bit app does not report it (MMX: mmx(), above).
    fn insn32(&mut self, i: &Instruction, f: &Func, entries: &BTreeSet<u64>, entry: u64) -> Option<String> {
        use Mnemonic as M;
        let m = i.mnemonic();
        let (ip, next) = (i.ip(), i.next_ip());
        if self.img.dos {
            if let Some(s) = dos::insn(i) {
                return Some(s);
            }
        }
        // segment registers in a flat address space: saving and restoring DS, ES and SS around a routine (Miles' mixer
        // does) moves the stack and nothing else; a pushed selector is the one Windows gives them (0x23). FS and GS
        // are left to the general case below, as are moves into segment registers.
        if matches!(m, M::Push | M::Pop) && i.op_count() == 1 && i.op_kind(0) == OpKind::Register && matches!(i.op_register(0), Register::DS | Register::ES | Register::SS) {
            let slot = i.stack_pointer_increment().unsigned_abs();
            return Some(if m == M::Push { format!("PUSH{b}(0x23);", b = slot * 8) } else { format!("R[RSP]=(u32)(R[RSP]+{slot});") });
        }
        let foreign = (0..i.op_count()).any(|n| i.op_kind(n) == OpKind::Register && { let r = i.op_register(n); !(r.is_gpr() || r.is_xmm() || r.is_st()) });
        let far = i.is_call_far() || i.is_call_far_indirect() || i.is_jmp_far() || i.is_jmp_far_indirect() || i.op_kind(0) == OpKind::NearBranch16;
        if foreign || far || i.encoding() == iced_x86::EncodingKind::D3NOW || matches!(m, M::Emms | M::Femms | M::Rdrand | M::Rdseed) {
            return Some(self.not_lifted(i));
        }
        let bits = if i.op_count() > 0 && matches!(i.op_kind(0), OpKind::Register | OpKind::Memory) { opsize(i, 0) * 8 } else { 32 };
        let (cut, flags_in) = (self.cut, self.flags_in);
        let dos = self.img.dos;
        let goto = |t: u64| -> String {
            if f.insns.contains_key(&t) && f.leaders.contains(&t) && (t == entry || !cut.contains(&t)) {
                format!("goto L_{t:x};")
            } else if entries.contains(&t) {
                tail_jump(t, dos, flags_in.contains(&t))
            } else {
                let save_flags = if dos { "c->eflags=eflags_get(c,&f);" } else { "" };
                format!("{save_flags}rt_call(c,0x{t:x}u);return;") // no lifted code there: the runtime reports it if reached
            }
        };
        let slot = i.stack_pointer_increment().unsigned_abs() as usize; // bytes pushed or popped
        let count = || if i.op_count() == 1 { "1".to_string() } else { format!("(u8){}", rd(i, 1).replace(&format!("(u{bits})"), "")) };
        let s = match m {
            M::Endbr32 | M::Fnop => String::new(),
            // ---- the stack: 4-byte slots (2-byte ones with an operand-size prefix) ----
            M::Push if slot == 4 || slot == 2 => {
                let v = if is_imm(i.op_kind(0)) && PATCH.with(|p| p.get())[2] == 0 { format!("(u{})0x{:x}ull", slot * 8, i.immediate(0)) } else { rd(i, 0) };
                format!("{{u{b} t={v};PUSH{b}(t);}}", b = slot * 8)
            }
            M::Pop if slot == 4 || slot == 2 => format!("{{u{b} t=POP{b}();{}}}", wr(i, 0, "t"), b = slot * 8),
            M::Call if is_near(i) => {
                let t = i.near_branch_target();
                if t == next {
                    format!("PUSH32(0x{next:x}u);") // `call $+5`: only pushes its return address
                } else if entries.contains(&t) {
                    dos_unwound(format!("PUSH32(0x{next:x}u);f_{t:x}(c);"), next)
                } else {
                    dos_unwound(format!("PUSH32(0x{next:x}u);rt_call(c,0x{t:x}u);"), next)
                }
            }
            M::Call => dos_unwound(format!("{{u32 t={};PUSH32(0x{next:x}u);rt_call(c,t);}}", rd(i, 0)), next),
            // a DOS program's: the flags go back to the caller (DOS extender helpers and hand-written routines
            // return a result in CF), and a return to an `int n; ret` stub runs it (Watcom's int386x pushes one)
            M::Ret if DOS.with(|d| d.get()) => format!("{{u32 t_=M32(R[RSP]);R[RSP]=(u32)(R[RSP]+{});c->eflags=eflags_get(c,&f);dos_ret(c,t_);return;}}", 4 + if i.op_count() == 1 { i.immediate(0) } else { 0 }),
            M::Ret => format!("R[RSP]=(u32)(R[RSP]+{});return;", 4 + if i.op_count() == 1 { i.immediate(0) } else { 0 }),
            M::Jmp if is_near(i) => goto(i.near_branch_target()),
            M::Jmp => {
                let mut s = format!("{{u32 t={};", rd(i, 0));
                if let Some(ts) = f.tables.get(&ip) {
                    s.push_str("switch(t){");
                    for &t in ts.iter().collect::<BTreeSet<_>>() {
                        if (f.insns.contains_key(&t) && f.leaders.contains(&t)) || entries.contains(&t) {
                            write!(s, "case 0x{t:x}u:{}", goto(t)).unwrap();
                        } // else: no instruction starts there; the runtime reports it if taken
                    }
                    s.push('}');
                } else if i.op0_kind() == OpKind::Register || is_table_jump(i) {
                    self.unresolved_at.insert(ip);
                    write!(s, "/*unresolved jmp at 0x{ip:x}*/").unwrap();
                } else {
                    self.pointer_jumps.insert(ip); // a tail call through an import slot, a vtable, a function pointer
                }
                s.push_str(if self.img.machine && musttail_indirect() { "{void(*fn_)(Cpu*)=rt_resolve(c,t);__attribute__((musttail)) return fn_(c);}}" } else { "rt_call(c,t);return;}" });
                s
            }
            M::Leave => "R[RSP]=(u32)R[RBP];R[RBP]=POP32();".into(),
            M::Enter => {
                let (size, level) = (i.immediate(0) & 0xFFFF, i.immediate(1) & 31);
                let mut s = String::from("{PUSH32((u32)R[RBP]);u32 fp=(u32)R[RSP];");
                for _ in 1..level {
                    s.push_str("R[RBP]=(u32)(R[RBP]-4);PUSH32(M32(R[RBP]));");
                }
                if level > 0 {
                    s.push_str("PUSH32(fp);");
                }
                write!(s, "R[RBP]=fp;R[RSP]=(u32)(R[RSP]-{size});}}").unwrap();
                s
            }
            M::Pushad => "{u32 sp=(u32)R[RSP];PUSH32((u32)R[0]);PUSH32((u32)R[1]);PUSH32((u32)R[2]);PUSH32((u32)R[3]);PUSH32(sp);PUSH32((u32)R[5]);PUSH32((u32)R[6]);PUSH32((u32)R[7]);}".into(),
            M::Popad => "R[7]=POP32();R[6]=POP32();R[5]=POP32();R[RSP]=(u32)(R[RSP]+4);R[3]=POP32();R[2]=POP32();R[1]=POP32();R[0]=POP32();".into(),
            // EFLAGS: the arithmetic flags and DF from the function's flags, AC and ID (CPU detection toggles them) from the CPU
            M::Pushfd => "{u32 t=eflags_get(c,&f);PUSH32(t);}".into(),
            M::Popfd => "{u32 t=POP32();eflags_set(c,&f,t);}".into(),
            // ---- loops on ECX ----
            M::Loop | M::Loope | M::Loopne | M::Jecxz => {
                if m != M::Jecxz && !format!("{:?}", i.code()).ends_with("_ECX") {
                    return Some(self.not_lifted(i)); // counts in CX
                }
                let t = goto(i.near_branch_target());
                match m {
                    M::Jecxz => format!("if(!(u32)R[RCX]){{{t}}}"),
                    M::Loop => format!("R[RCX]=(u32)(R[RCX]-1);if((u32)R[RCX]){{{t}}}"),
                    M::Loope => format!("R[RCX]=(u32)(R[RCX]-1);if((u32)R[RCX]&&f.zf){{{t}}}"),
                    _ => format!("R[RCX]=(u32)(R[RCX]-1);if((u32)R[RCX]&&!f.zf){{{t}}}"),
                }
            }
            M::Jcxz => return Some(self.not_lifted(i)),
            // ---- string operations: count in ECX, direction from DF ----
            M::Cld => "f.df=0;".into(),
            M::Std => "f.df=1;".into(),
            _ if i.is_string_instruction() => {
                let (kind, size) = match m {
                    M::Movsb => ("movs", 1), M::Movsw => ("movs", 2), M::Movsd => ("movs", 4),
                    M::Stosb => ("stos", 1), M::Stosw => ("stos", 2), M::Stosd => ("stos", 4),
                    M::Lodsb => ("lods", 1), M::Lodsw => ("lods", 2), M::Lodsd => ("lods", 4),
                    M::Cmpsb => ("cmps", 1), M::Cmpsw => ("cmps", 2), M::Cmpsd => ("cmps", 4),
                    M::Scasb => ("scas", 1), M::Scasw => ("scas", 2), M::Scasd => ("scas", 4),
                    _ => return Some(self.not_lifted(i)), // ins, outs
                };
                // 16-bit addressing (CX, SI, DI) and FS / GS sources are not lifted
                if (0..i.op_count()).any(|n| matches!(i.op_kind(n), OpKind::MemorySegSI | OpKind::MemoryESDI)) || matches!(i.segment_prefix(), Register::FS | Register::GS) {
                    return Some(self.not_lifted(i));
                }
                let (n, u) = (size, size * 8);
                let (di, si) = ("R[RDI]=(u32)(R[RDI]+d);", "R[RSI]=(u32)(R[RSI]+d);");
                let one = match kind {
                    "stos" => format!("M{u}(R[RDI])=(u{u})R[0];{di}"),
                    "movs" => format!("M{u}(R[RDI])=M{u}(R[RSI]);{di}{si}"),
                    "lods" => format!("{}{si}", wreg(reg_of(size), &format!("M{u}(R[RSI])"))),
                    "cmps" => format!("(void)sub{u}(&f,M{u}(R[RSI]),M{u}(R[RDI]),0);{di}{si}"),
                    _ => format!("(void)sub{u}(&f,(u{u})R[0],M{u}(R[RDI]),0);{di}"),
                };
                let dir = format!("s32 d=f.df?-{n}:{n};");
                let dec = "R[RCX]=(u32)(R[RCX]-1);";
                let rep = i.has_rep_prefix() || i.has_repne_prefix();
                match kind {
                    "movs" | "stos" if rep => format!("rep_{kind}(c,f.df,{n});"),
                    "lods" if rep => format!("{{{dir}while((u32)R[RCX]){{{one}{dec}}}}}"),
                    _ if i.has_repe_prefix() => format!("{{{dir}while((u32)R[RCX]){{{one}{dec}if(!f.zf)break;}}}}"),
                    _ if i.has_repne_prefix() => format!("{{{dir}while((u32)R[RCX]){{{one}{dec}if(f.zf)break;}}}}"),
                    _ => format!("{{{dir}{one}}}"),
                }
            }
            M::Xlatb => "R[0]=(R[0]&~0xFFull)|M8((u32)(R[RBX]+(u8)R[0]));".into(),
            // ---- integer forms the 64-bit apps did not need ----
            M::Rcl | M::Rcr => wr(i, 0, &format!("{}{bits}(&f,{},{})", if m == M::Rcl { "rcl" } else { "rcr" }, rd(i, 0), count())),
            M::Imul if i.op_count() == 1 && bits == 8 => format!("{{s16 p=(s16)(s8)R[0]*(s8){};R[0]=(R[0]&~0xFFFFull)|(u16)p;f.cf=f.of=p!=(s8)p;}}", rd(i, 0)),
            M::Imul if i.op_count() == 1 && bits == 16 => format!("{{s32 p=(s32)(s16)R[0]*(s16){};R[0]=(R[0]&~0xFFFFull)|(u16)p;R[2]=(R[2]&~0xFFFFull)|(u16)(p>>16);f.cf=f.of=p!=(s16)p;}}", rd(i, 0)),
            M::Idiv if bits == 8 => format!("{{s16 n=(s16)R[0];s8 d=(s8){};s32 q;if(!d||(q=n/d)!=(s8)q)rt_trap(0x{ip:x});R[0]=(R[0]&~0xFFFFull)|(u16)((u8)(n%d)<<8|(u8)q);}}", rd(i, 0)),
            M::Idiv if bits == 16 => format!("{{s32 n=(s32)(((u32)(u16)R[2]<<16)|(u16)R[0]);s16 d=(s16){};s64 q;if(!d||(q=(s64)n/d)!=(s16)q)rt_trap(0x{ip:x});R[0]=(R[0]&~0xFFFFull)|(u16)q;R[2]=(R[2]&~0xFFFFull)|(u16)((s64)n%d);}}", rd(i, 0)),
            M::Bt | M::Bts | M::Btr | M::Btc if i.op_kind(0) == OpKind::Memory && i.op_kind(1) == OpKind::Register => {
                // a register bit offset reaches past the operand, in both directions
                let off = format!("(s{bits})R[{}]", gpr(i.op_register(1)));
                let addr = format!("(u32)({}+(u32)(({off})>>{})*{})", ea(i), if bits == 32 { 5 } else { 4 }, bits / 8);
                let n = format!("u32 n=({off})&{};", bits - 1);
                match m {
                    M::Bt => format!("{{{n}f.cf=(M{bits}({addr})>>n)&1;}}"),
                    _ if i.has_lock_prefix() => {
                        let (op, arg) = match m { M::Bts => ("or", format!("(u{bits})(1u<<n)")), M::Btr => ("and", format!("(u{bits})~(1u<<n)")), _ => ("xor", format!("(u{bits})(1u<<n)")) };
                        format!("{{{n}u{bits} o=LK_fetch_{op}(ATOM{bits}({addr}),{arg},5);f.cf=(o>>n)&1;}}")
                    }
                    _ => {
                        let new = match m { M::Bts => "v|(1u<<n)", M::Btr => "v&~(1u<<n)", _ => "v^(1u<<n)" };
                        format!("{{{n}u{bits} v=M{bits}({addr});f.cf=(v>>n)&1;M{bits}({addr})=(u{bits})({new});}}")
                    }
                }
            }
            // ---- x87: precision control, and what the 64-bit apps did not use ----
            M::Fadd | M::Faddp | M::Fiadd | M::Fsub | M::Fsubp | M::Fisub | M::Fsubr | M::Fsubrp | M::Fisubr | M::Fmul | M::Fmulp | M::Fimul | M::Fdiv | M::Fdivp | M::Fidiv | M::Fdivr | M::Fdivrp | M::Fidivr => farith(i, true),
            M::Fsqrt => "ST(0)=fprec(c,__builtin_sqrt(ST(0)));".into(),
            // (`fxch st(i)` decodes with two operands, st(0) first: the shared emitter exchanges st(0) with itself)
            M::Fxch => format!("{{double t=ST(0);ST(0)=ST({n});ST({n})=t;}}", n = if i.op_count() > 0 { sti(i.op_register(i.op_count() - 1)) } else { 1 }),
            M::Fsin => "ST(0)=sin(ST(0));c->fsw&=~0x400;".into(),
            M::Fcos => "ST(0)=cos(ST(0));c->fsw&=~0x400;".into(),
            M::Fsincos => "{double v=ST(0);ST(0)=sin(v);fpush(c,cos(v));c->fsw&=~0x400;}".into(),
            M::Fptan => "ST(0)=tan(ST(0));fpush(c,1.0);c->fsw&=~0x400;".into(),
            M::Fpatan => "{double r=atan2(ST(1),ST(0));fpop(c);ST(0)=r;}".into(),
            M::Fxtract => "fxtract(c);".into(),
            M::Fprem => "fprem(c,0);".into(),
            M::Fprem1 => "fprem(c,1);".into(),
            M::Rsqrtss | M::Rcpss => {
                let src = if i.op_kind(1) == OpKind::Register { format!("X[{}].ps[0]", i.op_register(1).number()) } else { format!("MF32({})", ea(i)) };
                format!("X[{}].ps[0]=1.0f/{};", i.op0_register().number(), if m == M::Rcpss { src } else { format!("__builtin_sqrtf({src})") })
            }
            M::Fdecstp => "c->ftop=(c->ftop-1)&7;".into(),
            M::Fincstp => "c->ftop=(c->ftop+1)&7;".into(),
            M::Ffreep => "fpop(c);".into(),
            _ => return None,
        };
        Some(s)
    }

    fn func(&mut self, entry: u64, f: &Func, entries: &BTreeSet<u64>) -> String {
        self.lazy = None;
        if !f.insns.contains_key(&entry) {
            // nothing decodes there (a code-looking value in data): reached only by mistake
            return format!("void f_{entry:x}(Cpu*__restrict c){{rt_trap(0x{entry:x}ull);}}\n");
        }
        let mut s = if !f.alts.is_empty() {
            // soft entries inside this function: one body, entered at the function's start or at one of them
            let mut w = format!("static void b_{entry:x}(Cpu*__restrict c,u64 at);\nvoid f_{entry:x}(Cpu*__restrict c){{b_{entry:x}(c,0);}}\n");
            for a in &f.alts {
                writeln!(w, "void f_{a:x}(Cpu*__restrict c){{b_{entry:x}(c,0x{a:x}ull);}}").unwrap();
            }
            write!(w, "static void b_{entry:x}(Cpu*__restrict c,u64 at){{Flags f={{0}};(void)f;switch(at){{").unwrap();
            for a in &f.alts {
                write!(w, "case 0x{a:x}ull:goto L_{a:x};").unwrap();
            }
            writeln!(w, "}}goto L_{entry:x};").unwrap();
            w
        } else if f.pads.is_empty() && self.img.elf {
            // a Linux app: entered at a return address when c->resume says so (rt/linux-x64/start.c, a forked process
            // and a longjmp go on from there)
            // (RESUME_FLAGS: a runtime that leaves lifted code at a loop's head, and enters it there again, gives the
            // loop its flags back: rt/cpu.h, GUEST_POLL_FLAGS)
            // (PROF_FN: nothing, but in a training run's modules: which functions ran, rt/cpu.h)
            let mut w = format!("void f_{entry:x}(Cpu*__restrict c){{PROF_FN(0x{entry:x}ull);Flags f={{0}};(void)f;if(__builtin_expect(c->resume!=0,0)){{u64 at=c->resume;c->resume=0;RESUME_FLAGS();switch(at){{");
            for r in f.rets.iter().filter(|r| f.insns.contains_key(r) && f.leaders.contains(r)) {
                write!(w, "case 0x{r:x}ull:goto L_{r:x};").unwrap();
            }
            writeln!(w, "}}rt_unimpl(at);}}goto L_{entry:x};").unwrap();
            w
        } else if f.pads.is_empty() {
            format!("void f_{entry:x}(Cpu*__restrict c){{Flags f={{0}};(void)f;goto L_{entry:x};\n")
        } else {
            // the landing: an exception resumes here (rt_restore_context); the body starts at the landing pad
            let mut w = format!("static void b_{entry:x}(Cpu*__restrict c,u64 resume);\nvoid f_{entry:x}(Cpu*__restrict c){{LANDING(b_{entry:x});}}\n");
            write!(w, "static void b_{entry:x}(Cpu*__restrict c,u64 resume){{Flags f={{0}};(void)f;if(resume){{switch(resume){{").unwrap();
            for p in &f.pads {
                if f.insns.contains_key(p) && f.leaders.contains(p) { // (a pad lifted as an entry of its own goes to the default)
                    write!(w, "case 0x{p:x}ull:goto L_{p:x};").unwrap();
                }
            }
            w.push_str("default:rt_call(c,resume);return;}}\n");
            write!(w, "goto L_{entry:x};\n").unwrap();
            w
        };
        if self.img.dos {
            // a DOS program's function starts with its caller's flags (`call __doserror` right after `int 21h`
            // reads CF): see the calls and returns below
            let first = s.find("Flags f={0};").expect("a function's flags");
            s.replace_range(first..first + "Flags f={0};".len(), "Flags f;eflags_set(c,&f,c->eflags);");
        }
        if self.img.machine {
            // the locals the memory macros of a machine's image use (rt/cpu.h): the address of the instruction that
            // runs, and the TLB of the code's privilege: the kernel's above the canonical hole, the user's below it
            let first = s.find("Flags f={0};(void)f;").expect("a function's flags");
            s.insert_str(first + "Flags f={0};(void)f;".len(), &format!("u64 ip_=0x{entry:x}ull;(void)ip_;TlbEntry*const tlb_={};(void)tlb_;", if entry >> 47 != 0 { "mmu_k" } else { "mmu_u" }));
            // a task that ends (Linux's do_task_dead): its host stack and C stack can go once it has switched away
            if self.img.named.get("do_task_dead").is_some_and(|v| v.0 == entry) { s = s.replacen(&format!("goto L_{entry:x};\n"), &format!("rt_task_dying(c);goto L_{entry:x};\n"), 1); }
        }
        if std::iter::once(entry).chain(f.alts.iter().copied()).any(|e| self.flags_in.contains(&e)) {
            // its code reads the flags a jump from another function leaves (flags_in, LF4); they come in `c->jf`
            let first = s.find("Flags f={0};").expect("a function's flags");
            s.replace_range(first..first + "Flags f={0};".len(), "Flags f=c->jf;");
        }
        if self.img.dos {
            let loads_ds = f.insns.values().any(|i| matches!(i.mnemonic(), Mnemonic::Lds) || (matches!(i.mnemonic(), Mnemonic::Mov | Mnemonic::Pop) && i.op_count() > 0 && i.op_kind(0) == OpKind::Register && i.op0_register() == Register::DS));
            // (an HMI driver's code reads its data through DS, whose base is where the program loaded it)
            let in_blob = dos::BLOBS.lock().unwrap().iter().any(|(h, n, _)| entry >= *h && entry < h + n);
            DOS_DS.with(|d| d.set(loads_ds || in_blob));
        }
        let head_len = s.len();   // the function's start; its body follows (split_body cuts the body into parts)
        // a loop that runs long in one call enters its function again at the loop's entry (rt/cpu.h AGAIN): the loops
        // that count their rounds (count_loops), by the instruction each is entered at, and the jumps back inside
        // them, which count too.
        // The count is on the ways back to that instruction from inside the loop (a jump to it, or the instruction
        // before it), not at the instruction: there it would be a way out of the loop ahead of the round's stores,
        // and the compiler keeps a register in memory through a loop that may leave before it stores (it may not
        // add a store to a path that had none). Measured on a benchmark's loop of 40 instructions: with the count at
        // the entry, 8 stores to the Cpu a round; on the way back, none, as with no count.
        // And the function comes back in at that instruction, the loop's one way in: a second way in would make it
        // code the compiler does not treat as a loop.
        let again_ok = f.pads.is_empty() && f.alts.is_empty() && !self.img.dos && !self.img.machine && again_span() != 0
            && self.rare.as_ref().map_or(true, |r| r.contains(&entry));
        let mut again: BTreeMap<u64, BTreeSet<u64>> = BTreeMap::new();
        let mut ticks: BTreeSet<u64> = BTreeSet::new();
        if again_ok {
            // (with resume_clone, a resume entry is in the r_ copy, not a second way into the loop of f_ itself)
            for (e, body) in count_loops(f, entry, entries, self.cut, self.img.elf && !resume_clone_on()) {
                if body.iter().map(|a| f.insns[a].len() as u64).sum::<u64>() < again_span() { continue; }
                ticks.extend(body.iter().copied().filter(|a| { let i = &f.insns[a]; matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch) && is_near(i) && i.near_branch_target() <= *a && i.near_branch_target() != e && body.contains(&i.near_branch_target()) }));
                again.insert(e, body);
            }
            // (a jump back inside a loop that counts, to the entry of a loop inside it that counts for itself: that count)
            ticks.retain(|a| !again.get(&f.insns[a].near_branch_target()).is_some_and(|body| body.contains(a)));
        }
        // instructions that overlap (a jump into the middle of another, Watcom's `test ax, imm` that hides a `mov` in its
        // immediate): the one before falls through to an instruction further on, which then needs a label
        let mut joins: BTreeSet<u64> = BTreeSet::new();
        { let mut prev = 0; for (&ip, i) in &f.insns { if prev != 0 && prev != ip && f.insns.contains_key(&prev) { joins.insert(prev); } prev = i.next_ip(); } }
        let mut prev_next = 0;
        let mut prev_ip = 0;
        // (a 32-bit program's direction flag is one of the function's flags too, and no instruction's list of flags
        // names it: its loops keep them all)
        let again_at = |t: u64| format!("{}(0x{t:x}ull,f_{entry:x});", if self.img.bits == 32 || flags_live_at(&f.insns, t) { "AGAIN_F" } else { "AGAIN" });
        for (&ip, i) in &f.insns {
            // a gap in the decoded code: the block before it must not run into this one
            if prev_next != 0 && prev_next != ip {
                if joins.contains(&prev_next) { writeln!(s, "goto L_{prev_next:x};").unwrap(); } else { writeln!(s, "rt_trap(0x{prev_next:x}ull);").unwrap(); }
            }
            // (a loop that counts, entered here: the instruction before, when it is the loop's, counts the round)
            if again.get(&ip).is_some_and(|body| prev_next == ip && body.contains(&prev_ip)) { writeln!(s, "{}", again_at(ip)).unwrap(); }
            if f.leaders.contains(&ip) || joins.contains(&ip) {
                self.lazy = None;   // (flags from elsewhere arrive at a label)
                writeln!(s, "L_{ip:x}:;").unwrap();
                if self.trace_pc { writeln!(s, "rt_pc(c,0x{ip:x}u);").unwrap(); }
            }
            if again.contains_key(&ip) { self.lazy = None; writeln!(s, "A_{ip:x}:;").unwrap(); }
            // a DOS program's code that it writes over (an immediate, a displacement: dos.rs): those fields from memory
            let mut patch = [0u64; 4];
            if self.img.dos && self.img.patched.range(ip..i.next_ip()).next().is_some() {
                if let Some((a, d, _)) = self.img.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) {
                    let mut dec = iced_x86::Decoder::with_ip(32, &d[(ip - a) as usize..], ip, iced_x86::DecoderOptions::NONE);
                    let ins = dec.decode();
                    let co = dec.get_constant_offsets(&ins);
                    let hit = |o: usize, n: usize| n > 0 && self.img.patched.range(ip + o as u64..ip + (o + n) as u64).next().is_some();
                    if co.has_displacement() && hit(co.displacement_offset(), co.displacement_size()) { patch[0] = ip + co.displacement_offset() as u64; patch[1] = co.displacement_size() as u64; }
                    if co.has_immediate() && hit(co.immediate_offset(), co.immediate_size()) { patch[2] = ip + co.immediate_offset() as u64; patch[3] = co.immediate_size() as u64; }
                    if patch == [0; 4] { eprintln!("dos: the code at 0x{ip:x} ({i}) is written over, not in a displacement or an immediate"); }
                }
            }
            PATCH.with(|p| p.set(patch));
            let mut body = self.insn(i, f, entries, entry);
            PATCH.with(|p| p.set([0; 4]));
            if i.rflags_modified() != 0 && self.lazy.is_none_or(|l| l.ip != ip) { self.lazy = None; }
            // (a return the program may have written over this instruction: dos.rs)
            if self.img.dos && self.img.patched.contains(&(ip | 1 << 63)) {
                body = format!("if(M8((u32)(0x{ip:x} + dos_code_delta))==0xC3){{u32 t_=M32(R[RSP]);R[RSP]=(u32)(R[RSP]+4);c->eflags=eflags_get(c,&f);dos_ret(c,t_);return;}}{body}");
            }
            // a DOS program's divide error goes to its exception handler (Daggerfall's skips the instruction with EAX
            // and EDX 0: its faction simulation divides by zero)
            if self.img.dos && matches!(i.mnemonic(), Mnemonic::Div | Mnemonic::Idiv) {
                let trap = format!("rt_trap(0x{:x});", i.ip());
                if let Some(k) = body.find(&trap) {
                    body.replace_range(k..k + trap.len(), &format!("{{dos_divide_error(c,0x{:x}u,0x{:x}u);}}else{{", i.ip(), i.next_ip()));
                    body.insert(body.len() - 1, '}');
                }
            }
            // a DOS app: its interrupts (the timer, the keyboard) are taken on each jump back (rt/dos/irq.c), where a
            // loop waiting for a tick the handler counts goes round
            if self.img.dos && matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch) && is_near(i) && i.near_branch_target() <= ip {
                let t = i.near_branch_target();
                body = body.replace(&format!("goto L_{t:x};"), &format!("{{DOS_POLL();goto L_{t:x};}}"));
            }
            if ticks.contains(&ip) {
                let t = i.near_branch_target();
                body = body.replace(&format!("goto L_{t:x};"), &format!("{{AGAIN_TICK();goto L_{t:x};}}"));
            }
            if again_ok && matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch) && is_near(i) {
                let t = i.near_branch_target();
                if again.get(&t).is_some_and(|body| body.contains(&ip)) {
                    body = body.replace(&format!("goto L_{t:x};"), &format!("{{{}goto L_{t:x};}}", again_at(t)));
                }
            }
            // (and a jump through a table, back to the entry of a loop this instruction is in)
            if again_ok && i.flow_control() == FlowControl::IndirectBranch {
                for &t in f.tables.get(&ip).into_iter().flatten().collect::<BTreeSet<_>>() {
                    if again.get(&t).is_some_and(|body| body.contains(&ip)) {
                        body = body.replace(&format!("goto L_{t:x};"), &format!("{{{}goto L_{t:x};}}", again_at(t)));
                    }
                }
            }
            if self.img.machine && !body.is_empty() {
                // the instruction's address, for the fault it may raise; its stores as calls (MW64...); an
                // interrupt is taken at the function's start and at each jump back (rt_poll)
                // (on a jump back, the interrupt is taken on the edge itself: at its target, which is a label)
                let back = matches!(i.flow_control(), FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch) && is_near(i) && i.near_branch_target() <= ip;
                if back {
                    let t = i.near_branch_target();
                    body = body.replace(&format!("goto L_{t:x};"), &format!("{{{}(0x{t:x}ull);goto L_{t:x};}}", if flags_live_at(&f.insns, t) { "POLL_F" } else { "POLL" }));
                }
                body = format!("ip_=0x{ip:x}ull;{}{}", if ip == entry { format!("POLL(0x{ip:x}ull);") } else { String::new() }, machine_stores(&body));
            }
            if !body.is_empty() {
                writeln!(s, "{body}").unwrap();
            }
            prev_next = match i.flow_control() {
                FlowControl::Next | FlowControl::Call | FlowControl::IndirectCall | FlowControl::ConditionalBranch => i.next_ip(),
                _ => 0,
            };
            prev_ip = ip;
            // fallthrough into code this function does not hold (another function's entry)
            if prev_next != 0 && !f.insns.contains_key(&prev_next) {
                if entries.contains(&prev_next) {
                    writeln!(s, "{}", tail_jump(prev_next, self.img.dos, self.flags_in.contains(&prev_next))).unwrap();
                } else {
                    writeln!(s, "rt_trap(0x{prev_next:x}ull);").unwrap(); // runs off decoded code: not reached by real code
                }
                prev_next = 0;
            }
        }
        // a body too large for clang to compile in reasonable time: in parts (split_body)
        let plain = f.alts.is_empty();
        if f.pads.is_empty() && !self.img.elf && !self.img.dos && !self.img.machine && std::env::var_os("LIFTER_MUSTTAIL").is_none() && s.len() - head_len > part_bytes() {
            // (a body in parts is a loop over its parts already: its jumps back stay as they were)
            let body = s[head_len..].replace("AGAIN_F(", "AGAIN_NO(").replace("AGAIN(", "AGAIN_NO(").replace("AGAIN_TICK();", "");
            return split_body(entry, &s[..head_len], &body, plain);
        }
        if !again.is_empty() {
            let with_call = again.values().filter(|body| body.iter().any(|a| matches!(f.insns[a].flow_control(), FlowControl::Call | FlowControl::IndirectCall))).count();
            self.again = [self.again[0] + 1, self.again[1] + again.len() as u32, self.again[2] + with_call as u32];
            // (a function a jump passes the flags to starts with them, LF4: AGAIN_ENTER puts the loop's own back)
            let at = ["Flags f={0};(void)f;", "Flags f=c->jf;(void)f;"].iter().find_map(|h| s[..head_len].find(h).map(|p| p + h.len())).expect("a function's flags");
            let mut w = String::from("AGAIN_HEAD();if(__builtin_expect(c->again!=0,0)){switch(AGAIN_ENTER()){");
            for t in again.keys() { write!(w, "case 0x{t:x}ull:goto A_{t:x};").unwrap(); }
            w.push_str("}rt_unimpl(0);}");
            s.insert_str(at, &w);
        }
        // LIFTER_LOCAL_REGS=1 (a Linux app's plain functions): the registers in a local array, so that clang may keep them
        // in wasm locals across a loop; c->r is shared memory (wasm32-wasip1-threads), so clang may not move a store to
        // it out of a loop by itself. In sync with c->r around each statement that hands c to anyone, and at returns.
        // A loop that counts its rounds (AGAIN) leaves through rt_again: AGAIN_SYNC writes rl to c->r there; re-entered,
        // the function fills rl from c->r before its AGAIN switch. (LIFTER_LOCAL_REGS_AGAIN=0: not with AGAIN, as before.)
        let again_ok = again.is_empty() || std::env::var("LIFTER_LOCAL_REGS_AGAIN").map(|v| v != "0").unwrap_or(true);
        let lr_base = local_regs() != 0 && again_ok && self.img.elf && f.pads.is_empty() && f.alts.is_empty() && !self.img.dos && !self.img.machine && s[..head_len].contains("PROF_FN(");
        if lr_base
            && (local_regs() == 2 || match lr_call_bytes() { Some(per) => has_sparse_loop(&s, head_len, per), None => has_loop(&s, head_len) }) {
            let mut t = local_regs_fn(&s, head_len, entry);
            if !again.is_empty() { t = format!("#undef AGAIN_SYNC\n#define AGAIN_SYNC() __builtin_memcpy(c->r,rl,sizeof rl)\n{t}"); }
            t.push_str("}\n#undef R\n#define R (c->r)\n");
            if !again.is_empty() { t.push_str("#undef AGAIN_SYNC\n#define AGAIN_SYNC() ((void)0)\n"); }
            return t;
        }
        // LIFTER_REGARGS: a function whose registers are not in rl has the body with rl after RA_PART too, for the
        // copy that takes them as arguments (regargs), if a body with rl calls it
        if lr_base && again.is_empty() && regargs_on() && s.len() - head_len <= regargs_max() {
            let mut t = local_regs_fn(&s, head_len, entry);
            t.push_str("}\n#undef R\n#define R (c->r)\n");
            s.push_str("}\n");
            s.push(RA_PART);
            s.push_str(&t);
            return s;
        }
        s.push_str("}\n");
        s
    }
}

/// A function's code as a graph: each instruction's successors and predecessors inside the function, by its place
/// in the function's instructions (which are in address order).
struct Flow { at: Vec<u64>, succ: Vec<Vec<u32>>, pred: Vec<Vec<u32>> }
impl Flow {
    /// (Padding that falls into a function's entry is no edge here: a call that never returns, the padding
    /// after it, then the next function, which a function is not cut at. mingw's 32-bit start-up ends so, and the
    /// function after it jumps to its start: the whole of it looked like a loop.)
    /// (Nor is a jump to another function's entry that this function's instructions run through, `cut`: it is
    /// written as a call of that function, so no loop of this one goes round through it. Stockfish has 684
    /// such jumps back, each the jump back of a loop that is the other function's.)
    fn new(f: &Func, entry: u64, entries: &BTreeSet<u64>, cut: &BTreeSet<u64>) -> Flow {
        let other = |i: &Instruction| matches!(i.mnemonic(), Mnemonic::Nop | Mnemonic::Int3) && entries.contains(&i.next_ip());
        let stays = |i: &Instruction| is_near(i) && (i.near_branch_target() == entry || !cut.contains(&i.near_branch_target()));
        let at: Vec<u64> = f.insns.keys().copied().collect();
        let index = |a: u64| at.binary_search(&a).ok().map(|k| k as u32);
        let mut succ = vec![Vec::new(); at.len()];
        let mut pred = vec![Vec::new(); at.len()];
        for (k, i) in f.insns.values().enumerate() {
            let mut to: Vec<u64> = Vec::new();
            match i.flow_control() {
                FlowControl::Return | FlowControl::Exception => {}
                FlowControl::UnconditionalBranch => if stays(i) { to.push(i.near_branch_target()); },
                FlowControl::ConditionalBranch => { to.push(i.next_ip()); if stays(i) { to.push(i.near_branch_target()); } }
                FlowControl::IndirectBranch => to.extend(f.tables.get(&i.ip()).into_iter().flatten().copied()),
                _ => if !other(i) { to.push(i.next_ip()); },
            }
            for t in to.into_iter().filter_map(index) {
                if !succ[k].contains(&t) { succ[k].push(t); pred[t as usize].push(k as u32); }
            }
        }
        Flow { at, succ, pred }
    }
    /// What `from` reaches along `edges`, among the instructions `inside` holds.
    fn reach(&self, from: u32, edges: &[Vec<u32>], inside: &[bool]) -> Vec<bool> {
        let mut seen = vec![false; self.at.len()];
        let mut work = vec![from];
        seen[from as usize] = true;
        while let Some(k) = work.pop() {
            for &t in &edges[k as usize] {
                if inside[t as usize] && !seen[t as usize] { seen[t as usize] = true; work.push(t); }
            }
        }
        seen
    }
    /// The loops among the instructions `inside` holds: each largest set of them where every one reaches every
    /// other. A loop has a jump back in it (code that only falls through goes forward), so each is found from one.
    fn loops(&self, inside: &[bool]) -> Vec<Vec<u32>> {
        let mut found: Vec<Vec<u32>> = Vec::new();
        let mut taken = vec![false; self.at.len()];
        for j in 0..self.at.len() {
            if !inside[j] || taken[j] { continue; }
            let Some(&h) = self.succ[j].iter().find(|&&h| h as usize <= j && inside[h as usize]) else { continue };
            let (down, up) = (self.reach(h, &self.succ, inside), self.reach(j as u32, &self.pred, inside));
            if !down[j] { continue; }
            let body: Vec<u32> = (0..self.at.len() as u32).filter(|&k| down[k as usize] && up[k as usize]).collect();
            for &k in &body { taken[k as usize] = true; }
            found.push(body);
        }
        found
    }
}

/// The loops of a function that count their rounds, each as the instruction it is entered at and its instructions:
/// the loops with one way in, from the outermost inwards.
/// - Inside one with no call the search stops. Its inner loops add their rounds to its count: one that counted for
///   itself would be a second way into the outer loop, which the compiler then no longer treats as a loop.
/// - Inside one with a call the search goes on. The call stores and loads the registers on every round anyway, and
///   a round of it may never end (a program's main loop around the loop that does the work).
/// - A loop with two ways in is left alone (one more would not be the first, but the instruction to enter it at
///   again is not one place), and the loops inside it are looked at in turn.
/// `resumes`: a Linux app's function is entered where its calls return to as well (c->resume), each a way in.
fn count_loops(f: &Func, entry: u64, entries: &BTreeSet<u64>, cut: &BTreeSet<u64>, resumes: bool) -> Vec<(u64, BTreeSet<u64>)> {
    let fl = Flow::new(f, entry, entries, cut);
    let mut out = Vec::new();
    let mut work = vec![vec![true; fl.at.len()]];
    while let Some(inside) = work.pop() {
        for body in fl.loops(&inside) {
            let mut here = vec![false; fl.at.len()];
            for &k in &body { here[k as usize] = true; }
            // the ways in: from an instruction outside the loop, at the function's entry, where the function is resumed
            let ways: Vec<u32> = body.iter().copied().filter(|&k| fl.at[k as usize] == entry || (resumes && f.rets.contains(&fl.at[k as usize])) || fl.pred[k as usize].iter().any(|&p| !here[p as usize])).collect();
            let calls = body.iter().any(|&k| matches!(f.insns[&fl.at[k as usize]].flow_control(), FlowControl::Call | FlowControl::IndirectCall));
            if ways.len() == 1 {
                out.push((fl.at[ways[0] as usize], body.iter().map(|&k| fl.at[k as usize]).collect()));
                if !calls { continue; }
            }
            // (no way in: code nothing reaches, past a call that never returns)
            if !ways.is_empty() && body.len() > ways.len() {
                for &k in &ways { here[k as usize] = false; }
                work.push(here);
            }
        }
    }
    out
}

/// The functions whose loops count their rounds (rt/cpu.h AGAIN): the ones nothing shows are called often. A
/// function called often is compiled well by the engine after some calls, and the count would only cost it: each
/// loop that counts adds an entry to the function, which is code (Stockfish: 30% more with every function's
/// outermost loops counting) and keeps less of the function's state known across the loop.
/// Called often: called from inside a loop, or by itself, or by a function that is called often. The rest are the
/// program's entry, a thread's start, what those call once, and the functions only reached through a pointer.
fn rare_funcs(funcs: &BTreeMap<u64, Func>, cut: &BTreeSet<u64>, img: &Image) -> BTreeSet<u64> {
    let mut calls: BTreeMap<u64, Vec<u64>> = BTreeMap::new();
    let mut often: BTreeSet<u64> = BTreeSet::new();
    let entries: BTreeSet<u64> = funcs.keys().copied().collect();
    let mut ind_loop = false;
    for (&e, f) in funcs {
        let fl = Flow::new(f, e, &entries, cut);
        let mut looped = vec![false; fl.at.len()];
        for body in fl.loops(&vec![true; fl.at.len()]) {
            for k in body { looped[k as usize] = true; }
        }
        for (k, i) in f.insns.values().enumerate() {
            if matches!(i.flow_control(), FlowControl::IndirectCall) && looped[k] { ind_loop = true; }
            if !matches!(i.flow_control(), FlowControl::Call | FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch) || !is_near(i) { continue; }
            let t = i.near_branch_target();
            // (a jump to another function is a call of it; a jump to this one's entry is a loop)
            if funcs.contains_key(&t) && (i.flow_control() == FlowControl::Call || (t != e && (!f.insns.contains_key(&t) || cut.contains(&t)))) {
                if t == e || looped[k] { often.insert(t); }
                calls.entry(e).or_default().push(t);
            }
        }
    }
    // (LIFTER_AGAIN_TAKEN=1: a Linux app with a call through a pointer inside a loop: each function whose address is
    // in the image (4 bytes of a section: data or an operand) may be called from that loop, so is called often:
    // Doom's column and span drawers, through colfunc and spanfunc)
    if ind_loop && img.elf && std::env::var("LIFTER_AGAIN_TAKEN").is_ok_and(|v| v == "1") {
        // (not main: the entry passes its address to __libc_start_main, which calls it once)
        let start: BTreeSet<u64> = funcs.get(&img.entry).map(|f| f.insns.values().flat_map(|i| (0..i.op_count()).filter(|&o| matches!(i.op_kind(o), OpKind::Immediate32 | OpKind::Immediate32to64 | OpKind::Immediate64)).map(|o| i.immediate(o)).chain(i.is_ip_rel_memory_operand().then(|| i.ip_rel_memory_address())).collect::<Vec<u64>>()).collect()).unwrap_or_default();
        for (_, bytes, _) in &img.sections {
            for k in 0..bytes.len().saturating_sub(3) {
                let v = u64::from(u32::from_le_bytes([bytes[k], bytes[k + 1], bytes[k + 2], bytes[k + 3]]));
                if funcs.contains_key(&v) && v != img.entry && !start.contains(&v) { often.insert(v); }
            }
        }
    }
    // (LIFTER_AGAIN_COUNTS=FILE, a counting run's `count <address> <entries>` lines, rt/cpu.h PISCO_COUNT: a function
    // entered 64 times or more is called often, a thread's start or main that ran once still counts)
    if let Ok(p) = std::env::var("LIFTER_AGAIN_COUNTS") {
        for l in std::fs::read_to_string(&p).expect("LIFTER_AGAIN_COUNTS").lines() {
            let mut w = l.split_whitespace();
            if w.next() != Some("count") { continue; }
            let (Some(a), Some(n)) = (w.next().and_then(|a| u64::from_str_radix(a.trim_start_matches("0x"), 16).ok()), w.next().and_then(|n| n.parse::<u64>().ok())) else { continue };
            if n >= 64 && funcs.contains_key(&a) { often.insert(a); }
        }
    }
    let mut work: Vec<u64> = often.iter().copied().collect();
    while let Some(e) = work.pop() {
        for &t in calls.get(&e).map(|v| v.as_slice()).unwrap_or(&[]) {
            if often.insert(t) { work.push(t); }
        }
    }
    funcs.keys().filter(|e| !often.contains(e)).copied().collect()
}

/// The least code, in bytes, a loop holds for it to count its rounds and enter its function again (rt/cpu.h AGAIN;
/// LIFTER_AGAIN; 0: no loop does). The count costs a loop nothing that was measured (a loop of four instructions:
/// 424 ms without it, 423 with), so every loop does.
fn again_span() -> u64 {
    static SPAN: std::sync::OnceLock<u64> = std::sync::OnceLock::new();
    *SPAN.get_or_init(|| std::env::var("LIFTER_AGAIN").ok().and_then(|v| v.parse().ok()).unwrap_or(1))
}

/// One byte of state per byte of the executable sections: 0 nothing known, 1 the first byte of an instruction,
/// 2 the rest of an instruction, 3 a jump table.
struct Cover {
    lo: u64,
    map: Vec<u8>,
}
impl Cover {
    fn new(img: &Image) -> Cover {
        let lo = img.text.iter().map(|t| t.0).min().unwrap_or(0);
        let hi = img.text.iter().map(|t| t.1).max().unwrap_or(0);
        Cover { lo, map: vec![0; (hi - lo) as usize] }
    }
    fn get(&self, va: u64) -> u8 {
        if va < self.lo { 0 } else { self.map.get((va - self.lo) as usize).copied().unwrap_or(0) }
    }
    fn set(&mut self, va: u64, v: u8) {
        if va >= self.lo {
            if let Some(b) = self.map.get_mut((va - self.lo) as usize) {
                *b = v;
            }
        }
    }
    fn add(&mut self, f: &Func) {
        for (&ip, i) in &f.insns {
            if f.in_data(ip) {
                continue;
            }
            self.set(ip, 1);
            for a in ip + 1..i.next_ip() {
                if self.get(a) != 1 {
                    self.set(a, 2);
                }
            }
        }
        for &(a, e) in &f.data {
            for x in a..e {
                if self.get(x) == 0 {
                    self.set(x, 3);
                }
            }
        }
    }
    /// An instruction of `f` starts inside an instruction already here: one of the two is not code.
    fn clashes(&self, f: &Func) -> bool {
        f.insns.keys().any(|&a| self.get(a) == 2)
    }
}

/// The length of the padding instruction at the start of `b`, if it is one: `int3`, `nop`, `mov r,r`, `lea r,[r+0]`.
/// (`mov edi,edi` before `push ebp; mov ebp,esp` is a hot-patchable function's first instruction, not padding.)
fn padding(bits: u32, b: &[u8], ip: u64) -> Option<u64> {
    if b.starts_with(&[0x8B, 0xFF, 0x55, 0x8B, 0xEC]) {
        return None;
    }
    let i = Decoder::with_ip(bits, &b[..b.len().min(16)], ip, DecoderOptions::NONE).decode();
    let same = |r: Register| i.op_kind(0) == OpKind::Register && i.op0_register() == r && r.size() == 4;
    let pad = match i.mnemonic() {
        Mnemonic::Int3 | Mnemonic::Nop => true,
        Mnemonic::Mov => i.op_kind(1) == OpKind::Register && same(i.op_register(1)),
        Mnemonic::Lea => same(i.memory_base()) && i.memory_index() == Register::None && i.memory_displacement64() == 0,
        _ => false,
    };
    pad.then(|| i.len() as u64)
}

/// What the function discovery of a 32-bit app found.
struct Found {
    hard: BTreeSet<u64>,
    soft: BTreeSet<u64>,
    funcs: BTreeMap<u64, Func>,
    /// soft candidates left out: inside an instruction of the code reached from hard entries, or not code
    inside: usize,
    not_code: usize,
    /// soft entries found by their first bytes in code nothing referred to
    by_pattern: usize,
}

/// Function discovery without an exception table (32-bit code). Flags are local to a lifted function and a branch
/// to another entry is a call, so a wrong entry inside a function would silently lose flags. Therefore:
/// - hard entries cut functions: the entry points, the exports, the targets of direct calls;
/// - soft entries are lifted as functions of their own but cut nothing: code addresses in data (vtables, callbacks)
///   and in immediates (`push offset f`), and typical function starts in the code nothing else reached. The code of
///   a soft entry may also be part of another function.
/// A soft candidate inside an instruction of the code reached from hard entries, or that does not decode as code,
/// is no entry (a number that looks like an address).
fn discover32(img: &Image, roots: &BTreeSet<u64>, forced: &BTreeSet<u64>) -> Found {
    let mut hard = roots.clone();
    let slots: BTreeSet<u64> = img.imports.iter().map(|i| i.0).collect();
    let mut cand: BTreeSet<u64> = BTreeSet::new();
    for (va, d, _) in &img.sections {
        if img.is_code(*va) {
            continue;
        }
        for (k, w) in d.chunks_exact(4).enumerate() {
            let t = u64::from(u32::from_le_bytes(w.try_into().unwrap()));
            if img.is_code(t) && !slots.contains(&(va + 4 * k as u64)) {
                cand.insert(t);
            }
        }
    }
    // An image that merges its read-only data into its code section (D3DX's .text holds its import table and the C
    // runtime's tables of initializers): a relocated pointer there is a candidate as well. Pointers that are part of
    // an instruction (`push offset f`) are found by decoding too; a candidate inside known code is rejected below.
    // (every relocation that is not an import slot: the stretch of the code section that holds data is not "code")
    for &r in &img.relocs {
        if slots.contains(&r) {
            continue;
        }
        if let Some(t) = img.u32(r).map(u64::from) {
            if img.is_code(t) {
                cand.insert(t);
            }
        }
    }
    let in_data = cand.clone();
    cand.extend(forced.iter().copied());
    let mut soft: BTreeSet<u64> = BTreeSet::new();
    let mut rejected: BTreeMap<u64, bool> = BTreeMap::new(); // -> it is inside an instruction
    let mut patterns: BTreeSet<u64> = BTreeSet::new();
    let mut tried: BTreeSet<u64> = BTreeSet::new();
    let mut reconsidered: BTreeSet<u64> = BTreeSet::new();
    let mut funcs: BTreeMap<u64, Func> = BTreeMap::new();
    loop {
        loop {
            let before = (hard.len(), soft.len(), cand.len(), rejected.len());
            funcs.clear();
            // everything reached from the hard entries
            let mut work: Vec<u64> = hard.iter().rev().copied().collect();
            while let Some(e) = work.pop() {
                if funcs.contains_key(&e) {
                    continue;
                }
                let (f, calls, refs) = decode_func(img, e, &hard);
                for t in calls {
                    if img.is_code(t) && hard.insert(t) {
                        work.push(t);
                    }
                }
                cand.extend(refs);
                funcs.insert(e, f);
            }
            let mut known = Cover::new(img);
            for f in funcs.values() {
                known.add(f);
            }
            // the soft candidates against that code
            for &s in &cand.clone() {
                // a candidate turned down for lying inside an instruction of code that is no longer known (that code
                // was found from an entry since dropped) is looked at again, once
                if rejected.get(&s) == Some(&true) && known.get(s) != 2 && reconsidered.insert(s) {
                    rejected.remove(&s);
                }
                if hard.contains(&s) || rejected.contains_key(&s) {
                    continue;
                }
                if known.get(s) == 2 && !forced.contains(&s) {
                    rejected.insert(s, true);
                    soft.remove(&s);
                    continue;
                }
                // in a jump table or index table of known code: data
                if known.get(s) == 3 && !forced.contains(&s) {
                    rejected.insert(s, false);
                    soft.remove(&s);
                    continue;
                }
                let (f, calls, refs) = decode_func(img, s, &hard);
                if !forced.contains(&s) && (!f.insns.contains_key(&s) || (known.get(s) != 1 && (f.bad || known.clashes(&f) || !starts_as_code(&f, s)))) {
                    rejected.insert(s, false);
                    soft.remove(&s);
                    continue;
                }
                soft.insert(s);
                hard.extend(calls.into_iter().filter(|&t| img.is_code(t) && known.get(t) != 2));
                cand.extend(refs);
                funcs.insert(s, f);
            }
            soft.retain(|s| !hard.contains(s));
            // two soft functions that read the same bytes as different instructions: the one whose entry is inside
            // an instruction of the other is a number that looked like an address (unless that other one is doubted too)
            let inside_of = |skip: &BTreeSet<u64>| -> BTreeSet<u64> {
                let mut inner = Cover::new(img);
                for (e, f) in funcs.iter().filter(|(e, _)| soft.contains(e) && !skip.contains(e)) {
                    let _ = e;
                    for (&ip, i) in f.insns.iter().filter(|(ip, _)| !f.in_data(**ip)) {
                        (ip + 1..i.next_ip()).for_each(|a| inner.set(a, 2));
                    }
                    for &(a, e) in &f.data {
                        (a..e).for_each(|x| inner.set(x, 2));   // its tables: data
                    }
                }
                soft.iter().copied().filter(|s| inner.get(*s) == 2 && !forced.contains(s)).collect()
            };
            let doubted = inside_of(&BTreeSet::new());
            for s in inside_of(&doubted) {
                rejected.insert(s, true);
                soft.remove(&s);
                funcs.remove(&s);
            }
            if (hard.len(), soft.len(), cand.len(), rejected.len()) == before {
                break;
            }
        }
        let new = gap_scan(img, &funcs, &hard, &mut tried);
        if new.is_empty() {
            break;
        }
        patterns.extend(new.iter().copied());
        cand.extend(new);
    }
    if std::env::var_os("LIFTER_DEBUG").is_some() {
        let mut known = Cover::new(img);
        for (e, f) in &funcs {
            if hard.contains(e) {
                known.add(f);
            }
        }
        for s in &soft {
            let f = &funcs[s];
            eprintln!("soft 0x{s:x}: {} instructions, {}{}{}{}", f.insns.len(), if known.get(*s) == 1 { "in a hard function" } else { "on its own" }, if f.bad { ", runs into bytes that are no code" } else { "" }, if patterns.contains(s) { ", by pattern" } else { "" }, if in_data.contains(s) { ", in data" } else { "" });
        }
        for (s, inside) in &rejected {
            let by = if *inside { funcs.iter().find_map(|(e, f)| f.insns.values().find(|i| i.ip() < *s && *s < i.next_ip()).map(|i| format!(" (of 0x{:x}'s instruction at 0x{:x}{})", e, i.ip(), if hard.contains(e) { ", a hard entry" } else { "" }))).unwrap_or_default() } else { String::new() };
            eprintln!("no entry 0x{s:x}: {}{by}", if *inside { "inside an instruction" } else { "does not decode as code" });
        }
    }
    // a soft entry inside another function's code is one more way into that function's body, not a copy of its
    // code: first the hard functions, then the soft ones, the largest first (one that holds another comes before it)
    let mut owner: std::collections::HashMap<u64, u64> = std::collections::HashMap::new();
    for (&e, f) in funcs.iter().filter(|(e, _)| hard.contains(e)) {
        for &a in f.insns.keys() {
            owner.entry(a).or_insert(e);
        }
    }
    let mut order: Vec<u64> = soft.iter().copied().collect();
    order.sort_by_key(|s| (std::cmp::Reverse(funcs[s].insns.len()), *s));
    for s in order {
        match owner.get(&s).copied() {
            Some(body) => {
                funcs.remove(&s);
                let f = funcs.get_mut(&body).unwrap();
                f.alts.insert(s);
                f.leaders.insert(s);
            }
            None => {
                for &a in funcs[&s].insns.keys() {
                    owner.entry(a).or_insert(s);
                }
            }
        }
    }
    Found {
        by_pattern: patterns.iter().filter(|p| soft.contains(p)).count(),
        inside: rejected.values().filter(|&&v| v).count(),
        not_code: rejected.values().filter(|&&v| !v).count(),
        hard,
        soft,
        funcs,
    }
}

/// Function starts in the bytes of the executable sections that no function reached: `push ebp; mov ebp,esp`
/// (also behind `mov edi,edi`) and `push -1; push offset handler` anywhere; after known code or padding also
/// `sub esp,N` and anything on a 16-byte boundary. A start counts when what follows decodes as a function that
/// fits the code already known. Jump tables found on the way are skipped like code.
fn gap_scan(img: &Image, funcs: &BTreeMap<u64, Func>, hard: &BTreeSet<u64>, tried: &mut BTreeSet<u64>) -> Vec<u64> {
    let mut cover = Cover::new(img);
    for f in funcs.values() {
        cover.add(f);
    }
    let mut found = Vec::new();
    for &(start, end) in &img.text {
        let mut p = start;
        let mut edge = true; // p follows known code, a table or padding
        while p < end {
            if cover.get(p) != 0 {
                p += 1;
                edge = true;
                continue;
            }
            let Some(b) = img.bytes(p) else { break };
            // (a padding instruction of several bytes only where instructions are known to start: inside
            // bytes that are not understood, any two bytes may look like one)
            if let Some(n) = padding(img.bits, b, p).filter(|&n| n == 1 || edge) {
                p += n;
                edge = true;
                continue;
            }
            let frame = b.starts_with(&[0x55, 0x8B, 0xEC]) || b.starts_with(&[0x8B, 0xFF, 0x55, 0x8B, 0xEC])
                || (b.len() >= 7 && b.starts_with(&[0x6A, 0xFF, 0x68]) && img.is_code(u64::from(u32::from_le_bytes([b[3], b[4], b[5], b[6]]))));
            let weak = edge && (b.starts_with(&[0x83, 0xEC]) || b.starts_with(&[0x81, 0xEC]) || p % 16 == 0);
            if (frame || weak) && tried.insert(p) {
                let (f, _, _) = decode_func(img, p, hard);
                if f.insns.contains_key(&p) && !f.bad && !cover.clashes(&f) && (frame || plausible(&f)) {
                    cover.add(&f);
                    found.push(p);
                    continue;
                }
            }
            p += 1;
            edge = false;
        }
    }
    found
}
/// What decoded from a guessed start looks like a compiled function: it returns or jumps away, and holds
/// nothing a Windows program does not do (port I/O, privileged or segment instructions, `add [eax],al` runs).
fn plausible(f: &Func) -> bool {
    f.insns.values().any(|i| matches!(i.flow_control(), FlowControl::Return | FlowControl::UnconditionalBranch | FlowControl::IndirectBranch)) && !f.insns.values().any(odd)
}
/// An instruction no compiled Windows program holds: what tables and text look like when read as code.
fn odd(i: &Instruction) -> bool {
    use Mnemonic as M;
    // a DOS program does all of those (ports, interrupts, segment registers, far calls): only what data decodes to
    if DOS.with(|d| d.get()) {
        return matches!(i.mnemonic(), M::Int1 | M::Into | M::Bound | M::Arpl | M::Aaa | M::Aas | M::Aam | M::Aad | M::Daa | M::Das | M::Salc)
            || (i.len() == 2 && i.mnemonic() == M::Add && i.op_kind(0) == OpKind::Memory && i.memory_base() == Register::EAX && i.op_kind(1) == OpKind::Register && i.op_register(1) == Register::AL && i.memory_displacement64() == 0);
    }
    matches!(i.mnemonic(), M::In | M::Out | M::Insb | M::Insw | M::Insd | M::Outsb | M::Outsw | M::Outsd | M::Hlt | M::Cli | M::Sti | M::Iret | M::Iretd | M::Retf | M::Int1 | M::Into
        | M::Bound | M::Arpl | M::Les | M::Lds | M::Aaa | M::Aas | M::Aam | M::Aad | M::Daa | M::Das | M::Salc)
        || i.is_call_far() || i.is_jmp_far() || i.is_call_far_indirect() || i.is_jmp_far_indirect()
        || (0..i.op_count()).any(|n| i.op_kind(n) == OpKind::Register && i.op_register(n).is_segment_register())
        || (i.len() == 2 && i.mnemonic() == M::Add && i.op_kind(0) == OpKind::Memory && i.memory_base() == Register::EAX && i.op_kind(1) == OpKind::Register && i.op_register(1) == Register::AL && i.memory_displacement64() == 0)
}
/// The first instructions at a soft candidate, in a straight line: none of them is one only data decodes to.
/// (The whole function is not asked: a function may end in a call that does not return, with a table behind it.)
fn starts_as_code(f: &Func, entry: u64) -> bool {
    if f.insns.get(&entry).is_some_and(|i| i.mnemonic() == Mnemonic::Int3) {
        return false; // the padding between two functions
    }
    // hand-written routines that save DS and ES (Miles' mixer) push and pop them in pairs and return: those
    // pushes and pops are not data read as code
    let seg = |i: &Instruction, m: Mnemonic, r: Register| i.mnemonic() == m && i.op_count() == 1 && i.op_kind(0) == OpKind::Register && i.op_register(0) == r;
    let count = |m: Mnemonic, r: Register| f.insns.values().filter(|i| seg(i, m, r)).count();
    // (in pairs taken together: `push ds; pop es` copies DS into ES)
    let saves = f.insns.values().any(|i| i.flow_control() == FlowControl::Return)
        && [Register::DS, Register::ES].iter().map(|&r| count(Mnemonic::Push, r)).sum::<usize>() == [Register::DS, Register::ES].iter().map(|&r| count(Mnemonic::Pop, r)).sum::<usize>();
    let mut ip = entry;
    for _ in 0..24 {
        let Some(i) = f.insns.get(&ip) else { break };
        if odd(i) && !(saves && [Register::DS, Register::ES].iter().any(|&r| seg(i, Mnemonic::Push, r) || seg(i, Mnemonic::Pop, r))) {
            return false;
        }
        if !matches!(i.flow_control(), FlowControl::Next | FlowControl::Call | FlowControl::IndirectCall | FlowControl::ConditionalBranch) {
            break;
        }
        ip = i.next_ip();
    }
    true
}

#[cfg(not(target_family = "wasm"))]
fn main() {
    // (the backwards walk to a jump table's bound is recursive: give it room whatever the function's length)
    let done = std::thread::Builder::new().stack_size(256 << 20).spawn(lift).expect("thread").join();
    if done.is_err() {
        std::process::exit(101);
    }
}
// Built for WebAssembly (wasm32-wasip1, a research build: docs/research/builder-in-the-page.md) there are no threads:
// the main stack is made as large instead, by the link (-C link-arg=-zstack-size=268435456)
#[cfg(target_family = "wasm")]
fn main() { lift() }

fn lift() {
    // `--entries <file>`: --entry for each hex address of the file (a machine's program: libart names 5,000 functions)
    let mut args: Vec<String> = Vec::new();
    let mut raw = std::env::args();
    while let Some(a) = raw.next() {
        if a == "--entries" {
            let f = raw.next().expect("--entries <file>");
            for v in std::fs::read_to_string(&f).expect("--entries <file>").split_whitespace() { args.push("--entry".into()); args.push(v.to_string()); }
        } else { args.push(a); }
    }
    // a2c/difftest.py: the AArch64 front end's C for single instructions
    if args.len() == 3 && args[1] == "--a64-one" {
        match std::fs::read_to_string(&args[2]).map_err(|e| e.to_string()).and_then(|t| a64::one_lines(&t)) {
            Ok(o) => print!("{o}"),
            Err(e) => { eprintln!("lifter: {e}"); std::process::exit(1); }
        }
        return;
    }
    // rv2c/difftest.py: the RV64 front end's C for single instructions
    if args.len() == 3 && args[1] == "--rv64-one" {
        match std::fs::read_to_string(&args[2]) {
            Ok(t) => print!("{}", rv64::one_lines(&t)),
            Err(e) => { eprintln!("lifter: {e}"); std::process::exit(1); }
        }
        return;
    }
    if args.len() < 3 {
        eprintln!("usage: lifter <image.exe> <out.c> [--split N] [--base hex] [--entry hex]... [--entries <file>] [--only] [--have <file>] [--builtin name.dll]... [--dll-dir <folder>=<guest folder>]... [--load <file>=<name>]... [--trace-pc] [--machine] [--program <elf>]... [--user <name>] [--platform atari-2600|atari-800xl]");
        std::process::exit(2);
    }
    let exe = std::path::Path::new(&args[1]);
    // an aarch64 ELF: the AArch64 front end (a64.rs, a2c ported to Rust; runtime rt/linux-a64)
    if std::fs::read(exe).map(|d| a64::is_aarch64_elf(&d)).unwrap_or(false) {
        if let Err(e) = a64::lift(exe, std::path::Path::new(&args[2])) { eprintln!("lifter: {e}"); std::process::exit(1); }
        return;
    }
    // a riscv64 ELF: the RV64 front end (rv64.rs), which has its own translation and runtime (rt/linux-rv64)
    if std::fs::read(exe).map(|d| rv64::is_riscv64_elf(&d)).unwrap_or(false) {
        if let Err(e) = rv64::lift(exe, std::path::Path::new(&args[2])) { eprintln!("lifter: {e}"); std::process::exit(1); }
        return;
    }
    // --platform atari-2600: a cartridge, which has no header to know it by (atari2600.rs)
    if let Some(p) = args.iter().position(|a| a == "--platform").and_then(|i| args.get(i + 1)) {
        match p.as_str() {
            "atari-2600" => { if let Err(e) = atari2600::lift(exe, std::path::Path::new(&args[2])) { eprintln!("lifter: {e}"); std::process::exit(1); } return; }
            "atari-800xl" => { if let Err(e) = atari2600::lift_800xl(exe, std::path::Path::new(&args[2])) { eprintln!("lifter: {e}"); std::process::exit(1); } return; }
            other => { eprintln!("lifter: --platform {other}: only atari-2600 and atari-800xl are told this way (the other formats are known by their headers)"); std::process::exit(2); }
        }
    }
    let dir = exe.parent().unwrap_or(std::path::Path::new("."));
    let listing: Vec<String> = std::fs::read_dir(dir).map(|d| d.filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().into_owned()).collect()).unwrap_or_default();
    // --builtin name.dll: a DLL the app ships that is not lifted (the runtime answers for it: a recipe's choice)
    let builtin: Vec<&String> = args.iter().enumerate().filter(|(_, a)| *a == "--builtin").filter_map(|(i, _)| args.get(i + 1)).collect();
    // --dll-dir <folder>=<guest folder>: where else an imported DLL is looked for after the exe's folder (an image's
    // C:\WINDOWS\system32, given as c:/WINDOWS/system32): one found there is lifted with the app under its guest path
    let dll_dirs: Vec<(std::path::PathBuf, String, Vec<String>)> = args.iter().enumerate().filter(|(_, a)| *a == "--dll-dir").filter_map(|(i, _)| args.get(i + 1)).map(|a| {
        let (host, guest) = a.split_once('=').expect("--dll-dir <folder>=<guest folder>");
        let list = std::fs::read_dir(host).map(|d| d.filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().into_owned()).collect()).unwrap_or_default();
        (std::path::PathBuf::from(host), guest.trim_end_matches('/').to_string(), list)
    }).collect();
    // --load <file>=<name>: a DLL the app loads itself (LoadLibrary), which nothing imports: lifted with the app
    // under its name (its path in the app's folder, "main/gamex86.dll"), loaded on demand (rt/process.c). The
    // DLLs only such a DLL imports are loaded on demand too.
    let loads: Vec<(String, std::path::PathBuf)> = args.iter().enumerate().filter(|(_, a)| *a == "--load").filter_map(|(i, _)| args.get(i + 1)).map(|a| {
        let (host, name) = a.split_once('=').expect("--load <file>=<name>");
        (name.replace('\\', "/"), std::path::PathBuf::from(host))
    }).collect();
    let mut mods: Vec<(String, Image)> = Vec::new();
    let mut eager = 0usize;   // the modules the exe's imports reach: mods[..eager]
    let mut queue = vec![(exe.file_name().unwrap().to_string_lossy().into_owned(), exe.to_path_buf())];
    // --program <elf>: a machine's image (a kernel) with the programs it will run (static ELFs at their own addresses,
    // as its initramfs has them): lifted into the same module, and found by address when the kernel runs them
    for p in args.iter().enumerate().filter(|(_, a)| *a == "--program").filter_map(|(i, _)| args.get(i + 1)) {
        let path = std::path::PathBuf::from(p);
        queue.insert(0, (path.file_name().unwrap().to_string_lossy().into_owned(), path));
    }
    let mut pending_loads = loads.clone(); pending_loads.reverse();
    loop {
        let Some((name, path)) = queue.pop().or_else(|| { if eager == 0 { eager = mods.len(); } pending_loads.pop() }) else { break };
        let base_name = name.rsplit('/').next().unwrap_or(&name).to_string();
        if mods.iter().any(|(n, _)| n.rsplit('/').next().unwrap_or(n).eq_ignore_ascii_case(&base_name)) { continue; }
        if mods.iter().any(|(n, _)| n.eq_ignore_ascii_case(&name)) { continue; }
        let data = std::fs::read(&path).expect("read image");
        let img = Image::load(&data, args.iter().any(|a| a == "--machine")).unwrap_or_else(|e| panic!("{name}: {e}"));
        for (_, imp) in &img.imports {
            let dll = imp.split('!').next().unwrap();
            if builtin.iter().any(|b| b.eq_ignore_ascii_case(dll)) { continue; }
            // service libraries the GDK ships beside an app (HTTP, curl, PIX markers) stay the runtime's: offline,
            // their calls fail, nothing leaves the machine
            const RUNTIME: [&str; 3] = ["libhttpclient.dll", "xcurl.dll", "winpixeventruntime.dll"];
            if RUNTIME.contains(&dll.to_ascii_lowercase().as_str()) { continue; }
            if let Some(file) = listing.iter().find(|f| f.eq_ignore_ascii_case(dll)) {
                queue.push((file.clone(), dir.join(file))); // a DLL the app ships: lifted with it
            } else if let Some((host, guest, file)) = dll_dirs.iter().find_map(|(h, g, l)| l.iter().find(|f| f.eq_ignore_ascii_case(dll)).map(|f| (h, g, f))) {
                queue.push((format!("{guest}/{file}"), host.join(file))); // a DLL of the image's system folder
            }
        }
        mods.push((name, img));
    }
    if eager == 0 { eager = mods.len(); }
    // --machine, or an image in the upper half of the address space: the image is a machine's (a kernel,
    // rt/microvm-x64), and its addresses are the machine's virtual ones
    // --user <name>: a program a machine's kernel runs, lifted on its own (its names prefixed with <name>), so that
    // programs at the same addresses can be in one module; the machine finds which one runs by its bytes
    let user = args.iter().position(|a| a == "--user").map(|i| args.get(i + 1).expect("--user <name>").clone());
    if user.is_some() {
        if mods.len() != 1 || !mods[0].1.elf { panic!("--user takes one ELF program"); }
        mods[0].1.machine = true;
    }
    let machine = mods.iter().any(|(_, m)| m.machine);
    if machine {
        // the kernel first (its tables, its symbols), then its programs; none may overlap another
        if !mods.iter().all(|(_, m)| m.elf) { panic!("a machine's image and its programs are ELFs"); }
        let k = mods.iter().position(|(_, m)| m.machine).unwrap(); let kernel = mods.remove(k); mods.insert(0, kernel);
        for (i, (a, ma)) in mods.iter().enumerate() { for (b, mb) in &mods[i + 1..] {
            if ma.base < mb.base + mb.size && mb.base < ma.base + ma.size { panic!("{b} overlaps {a} (one module holds programs at their own addresses)"); } } }
    }
    if mods[0].1.dos { mods[0].1.add_hmi_drivers(dir); }
    let bits = mods[0].1.bits;
    if let Some((name, m)) = mods.iter().find(|(_, m)| m.bits != bits) {
        panic!("{name}: a {}-bit image in a {bits}-bit app (32- and 64-bit images cannot be lifted together)", m.bits);
    }
    // where each image goes in guest memory (see docs/memory.md): the exe at 0x10000000 (or --base), the DLLs after it
    let first = args.iter().position(|a| a == "--base").map(|i| u64::from_str_radix(args[i + 1].trim_start_matches("0x"), 16).expect("--base hex"));
    let after = |m: &Image| (m.base + m.size + 0x10_FFFF) & !0xF_FFFF; // a 1 MiB gap between images
    if machine {
        // (nothing to place: no address of the image is an address of the module's memory)
    } else if first.is_none() && mods.iter().any(|(_, m)| m.fixed) {
        // an image linked without relocations stays where it is; the others go after the highest of those
        let mut next = 0;
        for (k, (name, m)) in mods.iter().enumerate().filter(|(_, (_, m))| m.fixed) {
            if m.base + m.size > 0x1_0000_0000 {
                panic!("{name}: the image was linked without relocations (/FIXED) and cannot be moved");
            }
            if let Some((other, _)) = mods[..k].iter().find(|(_, o)| o.fixed && o.base < m.base + m.size && m.base < o.base + o.size) {
                panic!("{name}: linked without relocations at the addresses of {other}, which was too");
            }
            next = next.max(after(m));
        }
        for (name, img) in mods.iter_mut().filter(|(_, m)| !m.fixed) {
            let from = img.base;
            img.rebase(next).unwrap_or_else(|e| panic!("{name}: {e}"));
            if from != img.base { eprintln!("{name}: moved from 0x{from:x} to 0x{:x} ({} relocations)", img.base, img.relocs.len()); }
            next = after(img);
        }
    } else {
        // 64-bit: several images start at 0x10000000, above the runtime's data; a 32-bit exe keeps its own base (its
        // layout leaves the runtime room below and above the images: tools/build-app.sh)
        let mut next = first.unwrap_or(if mods[0].1.base >= 0x1_0000_0000 || (mods.len() > 1 && bits == 64) || mods[0].1.ps5 { 0x1000_0000 } else { mods[0].1.base });
        for (name, img) in mods.iter_mut() {
            let from = img.base;
            img.rebase(next).unwrap_or_else(|e| panic!("{name}: {e}"));
            if from != img.base { eprintln!("{name}: moved from 0x{from:x} to 0x{:x} ({} relocations)", img.base, img.relocs.len()); }
            next = after(img);
        }
    }
    let (image_low, image_high) = (mods.iter().map(|(_, m)| m.base).min().unwrap(), mods.iter().map(|(_, m)| m.base + m.size).max().unwrap());
    // the addresses handed out for imports are only compared, never read: they keep their place unless an image is there
    let import_total: u64 = mods.iter().map(|(_, m)| m.imports.len() as u64).sum();
    let import_base = if mods.iter().any(|(_, m)| IMPORT_BASE < m.base + m.size && m.base < IMPORT_BASE + 8 * import_total.max(1)) { (image_high + 0x10_FFFF) & !0xF_FFFF } else { IMPORT_BASE };
    if bits == 32 && import_base + 8 * import_total > 0x1_0000_0000 {
        panic!("no room below 4 GiB for the import addresses");
    }
    // imports from a DLL we lift resolve to its exports here; the rest go to the runtime
    // (by file name: a DLL from the system folder is named by its guest path, "c:/WINDOWS/system32/x.dll")
    let lower: Vec<String> = mods.iter().map(|(n, _)| n.rsplit('/').next().unwrap_or(n).to_ascii_lowercase()).collect();
    let mut resolved: BTreeMap<u64, u64> = BTreeMap::new(); // IAT slot -> function
    for (_, img) in &mods {
        for (slot, imp) in &img.imports {
            let (dll, name) = imp.split_once('!').unwrap();
            if let Some(k) = lower.iter().position(|n| n == dll) {
                let target = mods[k].1.exports.iter().find(|(n, o, _)| if let Some(ord) = name.strip_prefix('#') { ord.parse::<u32>().ok() == Some(*o) } else { n == name }).map(|e| e.2);
                match target {
                    Some(t) => { resolved.insert(*slot, t); }
                    None => eprintln!("warning: {imp} is not exported by {}", mods[k].0),
                }
            }
        }
    }
    // one view of every image, for decoding
    let mut img = mods[0].1.clone();
    DOS.with(|d| d.set(img.dos));
    for (_, m) in mods.iter().skip(1) {
        img.sections.extend(m.sections.iter().cloned());
        img.raw.extend(m.raw.iter().cloned());
        img.text.extend(m.text.iter().cloned());
        img.pdata.extend(m.pdata.iter());
        img.unwind.extend(m.unwind.iter());
        img.imports.extend(m.imports.iter().cloned());
        img.exports.extend(m.exports.iter().cloned());
        img.ranges.extend(m.ranges.iter().cloned());
        img.relocs.extend(m.relocs.iter().copied());   // (discover32 takes relocated pointers as candidates)
        img.seeds.extend(m.seeds.iter().copied());     // (a machine's programs: where a jump table of theirs ends)
    }
    img.seeds.sort();
    img.seeds.dedup();
    // function entries: the entry point, the exception table, then every call target, to a fixpoint
    // (a chunk whose unwind information chains it to another entry's is part of that function, not one of its own:
    // LF5. It is an entry only if something else names it: a call, a pointer, an export, a jump from elsewhere)
    let mut entries: BTreeSet<u64> = img.pdata.keys().copied().filter(|&b| chunk_root(&img, b).is_none()).collect();
    let handlers: Vec<u64> = img.pdata.keys().filter_map(|&e| unwind_handler(&img, e)).collect();
    entries.extend(handlers);
    let funclets: Vec<u64> = img.pdata.keys().flat_map(|&e| msvc_funclets(&img, e)).collect();
    entries.extend(funclets);
    for (_, m) in &mods {
        entries.insert(m.entry);
        entries.extend(m.exports.iter().map(|e| e.2).filter(|&a| img.is_code(a)));
        entries.extend(m.seeds.iter().copied());
    }
    let mut funcs: BTreeMap<u64, Func> = BTreeMap::new();
    let mut found32: Option<Found> = None;
    if bits == 32 {
        // no exception table: hard entries (they cut functions) and soft ones (they do not), see discover32
        // --entry <hex>: a function start the lifter is told about (a soft entry it did not find, or left out)
        let forced: BTreeSet<u64> = args.iter().enumerate().filter(|(_, a)| *a == "--entry").map(|(i, _)| u64::from_str_radix(args[i + 1].trim_start_matches("0x"), 16).expect("--entry hex")).collect();
        let mut found = discover32(&img, &entries, &forced);
        entries = found.hard.union(&found.soft).copied().collect();
        funcs = std::mem::take(&mut found.funcs);
        found32 = Some(found);
    } else {
        // --entry <hex>: function starts the lifter is told of (a machine's program rebuilt from memory: the functions
        // its dynamic symbols name, which its loader may call through pointers it finds by name)
        for (i, _) in args.iter().enumerate().filter(|(_, a)| *a == "--entry") {
            if let Some(e) = args.get(i + 1).and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok()) { if img.is_code(e) { entries.insert(e); } }
        }
        // code addresses stored in data (function pointer tables, vtables). A static Linux program's switches are
        // tables of absolute addresses in data too: their slots, once a jump through them is found, are no
        // function's entry, and the functions are found again without them (else every case would be a function
        // of its own and the loop around the switch a recursion)
        // --only: a machine's program lifted in parts (web/lift.mjs): the functions the --entry list names and what they
        // call, not every function the image's symbols, unwind tables and data name. --have <file>: functions another
        // part holds already (hex, one a line): left out, and reached through the runtime (rt_call)
        let only = args.iter().any(|a| a == "--only");
        let have: BTreeSet<u64> = args.iter().position(|a| a == "--have").and_then(|i| args.get(i + 1)).map(|f| std::fs::read_to_string(f).expect("--have <file>"))
            .map(|t| t.split_whitespace().filter_map(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok()).collect()).unwrap_or_default();
        if only {
            entries = args.iter().enumerate().filter(|(_, a)| *a == "--entry").filter_map(|(i, _)| args.get(i + 1).and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok()))
                .filter(|&e| img.is_code(e) && !have.contains(&e)).collect();
        }
        // --shallow N: only the --entry functions and what they call, breadth first, up to about N instructions (a
        // machine's program lifted in seconds for a task that waits, tools/tabc-pisco: the rest is found through
        // rt_call in the other programs the runtime has, or met as a miss; the whole program is lifted meanwhile)
        let shallow: Option<usize> = args.iter().position(|a| a == "--shallow").map(|i| args[i + 1].parse().expect("--shallow N"));
        if let Some(budget) = shallow {
            let roots: Vec<u64> = args.iter().enumerate().filter(|(_, a)| *a == "--entry")
                .filter_map(|(i, _)| args.get(i + 1).and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok())).filter(|&e| img.is_code(e)).collect();
            entries = roots.iter().copied().collect();
            let mut queue: std::collections::VecDeque<u64> = roots.into_iter().collect();
            let mut n = 0;
            while let Some(e) = queue.pop_front() {
                if funcs.contains_key(&e) { continue; }
                let (f, calls, _) = decode_func(&img, e, &entries);
                n += f.insns.len();
                funcs.insert(e, f);
                if n >= budget { continue; }
                for t in calls { if img.is_code(t) && entries.insert(t) { queue.push_back(t); } }
            }
            entries.retain(|e| funcs.contains_key(e));
            // decoded again with every entry known: each function cut where another starts, as a whole lift does
            funcs.clear();
            for &e in &entries.clone() { funcs.insert(e, decode_func(&img, e, &entries).0); }
        }
        let roots = entries.clone();
        let mut slots: BTreeSet<u64> = BTreeSet::new();
        for _pass in 0..if shallow.is_some() { 0 } else { 3 } {
            entries = roots.clone();
            for (va, d, _) in &img.sections {
                if img.is_code(*va) || only {
                    continue;
                }
                for (k, w) in d.chunks_exact(8).enumerate() {
                    let t = u64::from_le_bytes(w.try_into().unwrap());
                    if img.is_code(t) && !slots.contains(&(va + 8 * k as u64)) && !img.imports.iter().any(|(s, _)| *s == va + 8 * k as u64) {
                        entries.insert(t);
                    }
                }
            }
            loop {
                let before = entries.len();
                let tables_before = bounded_tables(|m| m.len());
                funcs.clear();
                // (another part's functions end this part's: a jump there is a tail jump through the runtime)
                let known: BTreeSet<u64> = if have.is_empty() { entries.clone() } else { entries.union(&have).copied().collect() };
                for &e in &entries.clone() {
                    let (f, calls, _) = decode_func(&img, e, &known);
                    entries.extend(calls.into_iter().filter(|t| img.is_code(*t) && !have.contains(t)));
                    funcs.insert(e, f);
                }
                // a chained chunk that no function of its family reaches (a jump through a table not found, a pointer
                // in a register): an entry of its own, as every chunk was before LF5
                for (&k, &r) in &families(&img).0 {
                    if entries.contains(&k) || !entries.contains(&r) { continue; }
                    if !families(&img).1[&r].iter().any(|(b, _)| funcs.get(b).is_some_and(|f| f.insns.contains_key(&k))) {
                        entries.insert(k);
                        if std::env::var_os("LIFTER_LIST_CHUNKS").is_some() { eprintln!("chunk 0x{k:x} of 0x{r:x}: not reached from its function, an entry of its own"); }
                    }
                }
                // (and again while a function found a table another one's chunk takes: see bounded_tables)
                if entries.len() == before && bounded_tables(|m| m.len()) == tables_before {
                    break;
                }
            }
            if !img.elf { break; }
            let found: BTreeSet<u64> = funcs.values().flat_map(|f| f.data.iter().flat_map(|&(a, b)| (a..b).step_by(8))).collect();
            if found.is_subset(&slots) { break; }
            slots.extend(found);
        }
    }
    // a fallthrough into another function's entry is emitted as a call to it: make sure it exists
    let cut = found32.as_ref().map(|f| &f.hard).unwrap_or(&entries);
    // the entries a jump passes the flags to (LF4); a DOS program passes them to every function already
    let fl_in = if img.dos { BTreeSet::new() } else { flags_in(&funcs, &entries, cut) };
    if std::env::var_os("LIFTER_LIST_FLAGS").is_some() { for e in &fl_in { eprintln!("flags in at 0x{e:x}"); } }
    let mut em = Emit { bound: &resolved, trace_pc: args.iter().any(|a| a == "--trace-pc"), img: &img, unimpl: BTreeMap::new(), avx: 0, unresolved: 0, cut, flags_in: &fl_in, counted: BTreeSet::new(), unresolved_at: BTreeSet::new(), pointer_jumps: BTreeSet::new(), rare: None, again: [0; 3], lazy: None };
    // LIFTER_LR_CALL_BYTES: the functions whose direct calls reach a recursion (a loop's call of one of them counts)
    if backend::lr_call_bytes().is_some() {
        fn recurses(a: u64, funcs: &BTreeMap<u64, Func>, m: &mut BTreeMap<u64, bool>, on: &mut BTreeSet<u64>) -> bool {
            if let Some(&r) = m.get(&a) { return r; }
            let Some(f) = funcs.get(&a) else { return false };
            if !on.insert(a) { return true; }
            let r = f.insns.values().any(|i| i.flow_control() == FlowControl::Call && recurses(i.near_branch_target(), funcs, m, on));
            on.remove(&a); m.insert(a, r); r
        }
        let mut m = BTreeMap::new();
        for &a in funcs.keys() { recurses(a, &funcs, &mut m, &mut BTreeSet::new()); }
        let _ = backend::FN_RECURSES.set(m.into_iter().filter(|x| x.1).map(|x| x.0).collect());
    }
    // LIFTER_REGSETS=1: each function's registers read and written, itself and through what it calls (backend::REGSETS)
    if backend::regsets_on() && img.elf && !img.dos && !img.machine { let _ = backend::REGSETS.set(regsets(&funcs)); }
    if std::env::var("LIFTER_ZEXT").is_ok_and(|v| v == "1") && img.elf && !img.dos && !img.machine && img.bits == 64 { let z = zext_regs(&funcs); if std::env::var_os("LIFTER_LIST_ZEXT").is_some() { let mut v: Vec<_> = z.iter().collect(); v.sort(); for (a, m) in v { eprintln!("zext 0x{a:x} {m:04x}"); } } let _ = ZEXT.set(z); }
    if std::env::var("LIFTER_LIVEOUT").is_ok_and(|v| v == "1") && img.elf && !img.dos && !img.machine && local_regs() != 0 { let _ = backend::LIVEOUT.set(liveout(&funcs, &img)); }
    if std::env::var_os("LIFTER_AGAIN_ALL").is_none() && !img.dos && !img.machine && again_span() != 0 { em.rare = Some(rare_funcs(&funcs, cut, &img)); }
    let _ = em.img;
    let parts: usize = args.iter().position(|a| a == "--split").map(|i| args[i + 1].parse().expect("--split N")).unwrap_or(1).max(1);
    // (a 64-bit app's files stay as they were: cpu.h takes GUEST_BITS as 64 when it is not defined)
    // (LIFTED_CODE: guest memory as the runtime's own code cannot see it, rt/cpu.h GM)
    let mut header = String::from(if bits == 32 { "#define LIFTED_CODE 1\n#define GUEST_BITS 32\n#include \"cpu.h\"\n" } else { "#define LIFTED_CODE 1\n#include \"cpu.h\"\n" });
    // (a program lifted on its own: its name, for a training run's notes of what ran, rt/cpu.h PROF_FN)
    if let Some(u) = &user { header = format!("#define PROF_NAME \"{u}\"\n{header}"); }
    // a program lifted on its own (a machine's, lifted when it first runs and again when code of it is missed): its
    // functions' declarations in a header of their own, and each function in the part its address says, so that a
    // lift with a function more changes few parts' text and tools/build-side.sh compiles only those again
    let stable = user.is_some() && parts > 1;
    // the bodies first: which functions never return is read from their C (noreturn_body), for their declarations
    let mut lifted: Vec<(u64, String)> = Vec::with_capacity(funcs.len());
    let mut total = 0;
    for (e, f) in &funcs {
        total += f.insns.len();
        // a Linux app's sigsetjmp is its setjmp (no signal is ever delivered, so there is no mask to keep) and its
        // longjmp is the runtime's: it resumes in the lifted function that called setjmp (rt/linux-x64/jump.c)
        let body = match if img.machine { None } else { img.jumps.get(e) } {
            Some(2) if img.jumps.values().any(|k| *k == 1) => format!("void f_{e:x}(Cpu*__restrict c){{f_{:x}(c);}}\n", img.jumps.iter().find(|(_, k)| **k == 1).unwrap().0),
            Some(3) => format!("void f_{e:x}(Cpu*__restrict c){{rt_longjmp(c);}}\n"),
            // LIFTER_HLE=1: as the ABI says (rdi, rsi, rdx in; rax out; the other caller-saved registers are left as
            // they were, which no compiled caller reads), on guest memory as the host's: wasm's memory.copy and fill
            _ if !img.machine && img.named.iter().any(|(n, v)| n.starts_with("hle:") && v.0 == *e) => {
                let n = img.named.iter().find(|(n, v)| n.starts_with("hle:") && v.0 == *e).unwrap().0.trim_start_matches("hle:");
                let n = n.split('@').next().unwrap();
                let op = match n {
                    // (up to 32 bytes by loads then stores, which an overlap leaves right: V8's memory.copy is a call)
                    "memcpy" | "memmove" => "u64 d=c->r[7];unsigned char*D=GM(EA(d));const unsigned char*S=GM(EA(c->r[6]));uptr n=(uptr)c->r[2];\
if(n>=8&&n<=16){u64 a=*(u64a*)S,b=*(u64a*)(S+n-8);*(u64a*)D=a;*(u64a*)(D+n-8)=b;}\
else if(n>16&&n<=32){u64 a=*(u64a*)S,b=*(u64a*)(S+8),e=*(u64a*)(S+n-16),g=*(u64a*)(S+n-8);*(u64a*)D=a;*(u64a*)(D+8)=b;*(u64a*)(D+n-16)=e;*(u64a*)(D+n-8)=g;}\
else if(n>=4&&n<8){u32 a=*(u32a*)S,b=*(u32a*)(S+n-4);*(u32a*)D=a;*(u32a*)(D+n-4)=b;}\
else if(n>0&&n<4){unsigned char a=S[0],b=S[n>>1],e=S[n-1];D[0]=a;D[n>>1]=b;D[n-1]=e;}\
else if(n)__builtin_memmove(D,S,n);c->r[0]=d;",
                    "memset" => "u64 d=c->r[7];__builtin_memset(GM(EA(d)),(int)(u8)c->r[6],(uptr)c->r[2]);c->r[0]=d;",
                    "strlen" => "c->r[0]=(u64)__builtin_strlen((const char*)GM(EA(c->r[7])));",
                    // (the result in eax, rax's upper half zero, as the reference leaves it)
                    "memcmp" => "const unsigned char*A=GM(EA(c->r[7])),*B=GM(EA(c->r[6]));uptr n=(uptr)c->r[2],k=0;u32 r=0;\
for(;k<n;k++)if(A[k]!=B[k]){r=(u32)((int)A[k]-(int)B[k]);break;}c->r[0]=r;",
                    "bcmp01" => "uptr n=(uptr)c->r[2];c->r[0]=n&&__builtin_memcmp(GM(EA(c->r[7])),GM(EA(c->r[6])),n)?1:0;",
                    "strcmp1" => "const unsigned char*A=GM(EA(c->r[7])),*B=GM(EA(c->r[6]));u32 r=0;\
if(A!=B){uptr k=0;while(A[k]&&A[k]==B[k])k++;if(A[k]!=B[k])r=A[k]<B[k]?0xFFFFFFFFu:1;}c->r[0]=r;",
                    "strncmp1" => "const unsigned char*A=GM(EA(c->r[7])),*B=GM(EA(c->r[6]));uptr n=(uptr)c->r[2];u32 r=0;\
if(A!=B)for(uptr k=0;k<n;k++){if(A[k]!=B[k]){r=A[k]<B[k]?0xFFFFFFFFu:1;break;}if(!A[k])break;}c->r[0]=r;",
                    _ => unreachable!(),
                };
                format!("void f_{e:x}(Cpu*__restrict c){{PROF_FN(0x{e:x}ull);{op}c->r[RSP]+=8;}}\n")
            }
            // a machine's static-call trampoline (Linux's __SCT__*): the kernel rewrites it, so it is decoded as it is now
            _ if img.machine && img.named.iter().any(|(n, v)| n.starts_with("__SCT__") && v.0 == *e) => format!("void f_{e:x}(Cpu*__restrict c){{rt_static_call(c,0x{e:x}ull);}}\n"),
            _ => em.func(*e, f, &entries),
        };
        lifted.push((*e, body));
    }
    // a Linux app's functions that never return (I_Error, exit): declared so, a call to one ends its path in the
    // caller's C. A loop with such a call on a cold path (Doom's cmap_to_fb: I_Error for a depth it does not know)
    // would otherwise go through the call and back, so clang keeps its registers in c->r across the whole loop
    let noret: BTreeSet<u64> = if img.elf && !img.machine && !img.dos && user.is_none() && noreturn_on() {
        lifted.iter().filter(|(e, b)| noreturn_body(*e, main_part(b))).map(|(e, _)| *e).collect()
    } else { BTreeSet::new() };
    if !noret.is_empty() { eprintln!("{} functions never return (declared noreturn)", noret.len()); }
    // (LIFTER_LR_NORET=1, with LIFTER_LR_CALL_BYTES: a call of one does not count against rl in a loop, so a body
    // whose loops have one on a cold path is emitted again: Doom's cmap_to_fb, I_FinishUpdate's pixel loop)
    if !noret.is_empty() && local_regs() != 0 && lr_call_bytes().is_some() && std::env::var("LIFTER_LR_NORET").is_ok_and(|v| v == "1") {
        let _ = backend::FN_NORET.set(noret.clone());
        let calls_one = |b: &str| noret.iter().any(|t| b.contains(&format!("f_{t:x}(c);")));
        let mut n = 0;
        for (e, b) in lifted.iter_mut() {
            if b.starts_with("#undef") || noret.contains(e) || img.jumps.contains_key(e) || !calls_one(b) { continue; }
            let again = em.func(*e, &funcs[e], &entries);
            if again.starts_with("#undef") { *b = again; n += 1; }
        }
        if n > 0 { eprintln!("{n} functions with a loop that calls one have their registers in rl now"); }
    }
    // a Linux app's function with a loop and resume points: its resume entries in a copy of its own (resume_clone)
    if img.elf && !img.machine && !img.dos && user.is_none() && resume_clone_on() {
        let mut n = 0;
        for (e, b) in lifted.iter_mut() {
            let (m, rest) = b.split_at(main_part(b).len());
            if let Some(t) = resume_clone(*e, m) { *b = format!("{t}{rest}"); n += 1; }
        }
        if n > 0 { eprintln!("{n} functions with a loop have their resume entries in a copy (r_<addr>)"); }
    }
    // LIFTER_AGAIN_CLONE=1: a function whose loops count their rounds (rt/cpu.h AGAIN) counts them only in its first 64
    // calls, in a copy (a_<addr>); after that the engine has compiled it well, and its own body counts nothing (the
    // count, and the registers it keeps for the call it makes, cost Doom's column drawer, called through a pointer)
    if img.elf && !img.machine && !img.dos && user.is_none() && std::env::var("LIFTER_AGAIN_CLONE").is_ok_and(|v| v == "1") {
        let mut n = 0;
        let lim: Option<(u64, u64)> = std::env::var("LIFTER_AGAIN_CLONE_IN").ok().and_then(|v| { let (a, b) = v.split_once(':')?; Some((u64::from_str_radix(a, 16).ok()?, u64::from_str_radix(b, 16).ok()?)) });
        for (e, b) in lifted.iter_mut() {
            let (m, rest) = b.split_at(main_part(b).len());
            if lim.is_some_and(|l: (u64, u64)| *e < l.0 || *e >= l.1) { continue; }
            if let Some(t) = again_clone(*e, m) { *b = format!("{t}{rest}"); n += 1; }
        }
        if n > 0 { eprintln!("{n} functions count their loops' rounds in a copy, in their first 64 calls (a_<addr>)"); }
    }
    // LIFTER_REGARGS=1: a Linux app's functions with their registers in rl (LIFTER_LOCAL_REGS) take them as wasm
    // arguments and give back rax (regargs)
    // (the files as the bodies were: a body's second copy makes the files' clusters others, LIFTER_REGARGS_GRAPH=after)
    // (LIFTER_LIVEOUT: the files as if each return wrote all registers, backend::LO_MARK)
    let lo_norm: Option<Vec<(u64, String)>> = backend::LIVEOUT.get().map(|_| lifted.iter().map(|(e, b)| {
        let mut o = String::with_capacity(b.len()); let mut inside = false;
        for (k, part) in b.split(backend::LO_MARK).enumerate() { if k > 0 { inside = !inside; } if inside { o.push_str("__builtin_memcpy(c->r,rl,sizeof rl);"); } else { o.push_str(part); } }
        (*e, o)
    }).collect());
    if lo_norm.is_some() { for (_, b) in lifted.iter_mut() { if b.contains(backend::LO_MARK) { *b = b.replace(backend::LO_MARK, ""); } } }
    let len_pre: BTreeMap<u64, usize> = if let Some(n) = &lo_norm { n.iter().map(|(e, b)| (*e, main_part(b).len())).collect() } else if regargs_on() { lifted.iter().map(|(e, b)| (*e, main_part(b).len())).collect() } else { BTreeMap::new() };
    let graph_pre = if let (Some(n), true) = (&lo_norm, !stable && parts > 1 && split_graph_on()) {
        let main: Vec<(u64, String)> = n.iter().map(|(e, b)| (*e, main_part(b).to_string())).collect();
        Some(split_graph(&main, parts))
    } else if !stable && parts > 1 && split_graph_on() && regargs_on() && std::env::var("LIFTER_REGARGS_GRAPH").as_deref() != Ok("after") {
        let main: Vec<(u64, String)> = lifted.iter().map(|(e, b)| (*e, main_part(b).to_string())).collect();
        Some(split_graph(&main, parts))
    } else { None };
    if img.elf && !img.machine && !img.dos && user.is_none() && regargs_on() {
        let rs = regsets(&funcs);
        let n = regargs(&mut lifted, &noret, &rs);
        eprintln!("{} functions take their registers as arguments (ra_<addr>)", n.len());
    }
    for (_, b) in lifted.iter_mut() { if let Some(k) = b.find(RA_PART) { b.truncate(k); } }
    // LIFTER_COUNTS=FILE (a counting run's stderr, rt/cpu.h PISCO_COUNT: `count <address> <entries>`): a direct call
    // of a function entered fewer than 1/LIFTER_COLD_RATIO (16) of the times its caller was is cold there, never
    // inlined at that call (`[[clang::noinline]]`); a function the run never entered is declared cold
    let counts: Option<BTreeMap<u64, u64>> = std::env::var("LIFTER_COUNTS").ok().map(|p| std::fs::read_to_string(&p).expect("LIFTER_COUNTS").lines().filter_map(|l| {
        let mut w = l.split_whitespace();
        if w.next()? != "count" { return None; }
        Some((u64::from_str_radix(w.next()?.trim_start_matches("0x"), 16).ok()?, w.next()?.parse().ok()?))
    }).collect());
    if let Some(cn) = &counts {
        let ratio: u64 = std::env::var("LIFTER_COLD_RATIO").ok().and_then(|v| v.parse().ok()).unwrap_or(16);
        let mut n = 0;
        for (e, b) in lifted.iter_mut() {
            let ce = cn.get(e).copied().unwrap_or(0);
            if ce == 0 { continue; }
            let mut out = String::with_capacity(b.len() + 64);
            let mut rest: &str = b;
            while let Some(k) = rest.find("f_") {
                let (pre, post) = rest.split_at(k);
                let hex: String = post[2..].chars().take_while(|c| c.is_ascii_hexdigit()).collect();
                let ident_before = pre.chars().last().is_some_and(|c| c.is_ascii_alphanumeric() || c == '_');
                let call = !ident_before && post[2 + hex.len()..].starts_with("(c);");
                out.push_str(pre);
                if call {
                    if let Ok(t) = u64::from_str_radix(&hex, 16) {
                        if t != *e && cn.get(&t).copied().unwrap_or(0).saturating_mul(ratio) < ce { out.push_str("[[clang::noinline]]"); n += 1; }
                    }
                }
                out.push_str(&post[..2 + hex.len()]);
                rest = &post[2 + hex.len()..];
            }
            out.push_str(rest);
            *b = out;
        }
        eprintln!("{n} cold calls (LIFTER_COUNTS) not inlined");
    }
    // LIFTER_NOINLINE_BYTES=N: a function whose C is longer than N bytes is never inlined (clang's choice otherwise,
    // in the file it shares with its callers)
    let noinline_big: BTreeSet<u64> = match std::env::var("LIFTER_NOINLINE_BYTES").ok().and_then(|v| v.parse::<usize>().ok()) {
        Some(n) => lifted.iter().filter(|(_, b)| main_part(b).len() > n).map(|(e, _)| *e).collect(),
        None => BTreeSet::new(),
    };
    if !noinline_big.is_empty() { eprintln!("{} functions longer than LIFTER_NOINLINE_BYTES are not inlined", noinline_big.len()); }
    let mut decls = String::new();
    if user.is_some() { decls.push_str("extern u64 pic_delta;\n"); }
    for e in &entries {
        if noret.contains(e) { writeln!(decls, "__attribute__((noreturn)) void f_{e:x}(Cpu*c);").unwrap(); }
        else if counts.as_ref().is_some_and(|c| !c.contains_key(e)) { writeln!(decls, "__attribute__((cold)) void f_{e:x}(Cpu*c);").unwrap(); }
        else if noinline_big.contains(e) { writeln!(decls, "__attribute__((noinline)) void f_{e:x}(Cpu*c);").unwrap(); }
        else { writeln!(decls, "void f_{e:x}(Cpu*c);").unwrap(); }
    }
    for (e, b) in &lifted {
        if b.contains(&format!("u64 ra_{e:x}(Cpu*__restrict c,")) { writeln!(decls, "u64 ra_{e:x}(Cpu*c{});", ",u64".repeat(16)).unwrap(); }
    }
    let decls_name = format!("{}_decls.h", std::path::Path::new(&args[2]).file_stem().unwrap().to_string_lossy());
    if stable { writeln!(header, "#include \"{decls_name}\"").unwrap(); } else { header.push_str(&decls); }
    let mut bodies: Vec<String> = vec![header.clone(); parts];
    let mut sizes = vec![0usize; parts];
    let graph_part = if let Some(g) = graph_pre { g } else if !stable && parts > 1 && split_graph_on() { split_graph(&lifted, parts) } else { BTreeMap::new() };
    if !graph_part.is_empty() {
        // the clusters first, each to the file with the least C so far, largest first
        let mut cl: BTreeMap<u64, (usize, Vec<u64>)> = BTreeMap::new();
        for (e, b) in &lifted { if let Some(&r) = graph_part.get(e) { let x = cl.entry(r).or_default(); x.0 += len_pre.get(e).copied().unwrap_or(b.len()); x.1.push(*e); } }
        let mut cl: Vec<(usize, Vec<u64>)> = cl.into_values().collect();
        cl.sort_by(|a, b| b.0.cmp(&a.0));
        let by: BTreeMap<u64, &String> = lifted.iter().map(|(e, b)| (*e, b)).collect();
        for (n, es) in cl {
            let k = (0..parts).min_by_key(|&k| sizes[k]).unwrap();
            sizes[k] += n;
            for e in es { bodies[k].push_str(by[&e]); }
        }
    }
    for (e, body) in &lifted {
        let e = e;
        if graph_part.contains_key(e) { continue; }
        // (a body in parts: each part may go to another file)
        for piece in body.split(PIECE) {
            let k = if stable { 1 + ((e.wrapping_mul(0x9E3779B97F4A7C15) >> 40) as usize) % (parts - 1) } else { (0..parts).min_by_key(|&k| sizes[k]).unwrap() };
            sizes[k] += if body.contains(PIECE) { piece.len() } else { len_pre.get(e).copied().unwrap_or(piece.len()) };
            bodies[k].push_str(piece);
        }
    }
    // a machine's program: its code wherever the process maps the image (a library's address differs from run to run,
    // and a lift is kept for the next): each of the image's addresses in a body is moved by the module's pic_delta (0
    // where it was lifted; rt/microvm-x64/run.c sets it), and a switch on an address (a resume point, a jump table's
    // target) is on the address as lifted. The tables stay as lifted: the machine moves what it looks up
    if user.is_some() {
        for b in bodies.iter_mut() { *b = rebase(b, image_low, image_high); }
    }
    let mut out = std::mem::take(&mut bodies[0]);
    // dispatch table for indirect calls, sorted by guest address
    writeln!(out, "const unsigned fn_count={};", entries.len()).unwrap();
    writeln!(out, "const u64 fn_addrs[]={{{}}};", entries.iter().map(|e| format!("0x{e:x}ull")).collect::<Vec<_>>().join(",")).unwrap();
    writeln!(out, "void(*const fn_ptrs[])(Cpu*)={{{}}};", entries.iter().map(|e| format!("f_{e:x}")).collect::<Vec<_>>().join(",")).unwrap();
    if img.elf {
        // a Linux app: every return address, and the function (its index above) that can be entered there
        let index: BTreeMap<u64, usize> = entries.iter().enumerate().map(|(k, e)| (*e, k)).collect();
        let mut sites: BTreeMap<u64, usize> = BTreeMap::new();
        for (e, f) in &funcs {
            if img.jumps.contains_key(e) { continue; }
            // (a return address decoded by two functions, one of them from an entry that is no function's start,
            // which ran into the real one: entered in the closest, the one that starts last before it; librsvg's
            // bogus 0xb2083 took 0xba6c6, after __tls_get_addr, from 0xba6b9, and ran into a gap of its decoding)
            for r in f.rets.iter().filter(|r| f.insns.contains_key(r) && f.leaders.contains(r)) {
                let k = sites.entry(*r).or_insert(index[e]);
                if *e <= *r && entries.iter().nth(*k).map_or(true, |&o| o > *r || o < *e) { *k = index[e]; }
            }
        }
        writeln!(out, "const unsigned rt_resume_count={};", sites.len()).unwrap();
        writeln!(out, "const u64 rt_resume_at[]={{{}0}};", sites.keys().map(|a| format!("0x{a:x}ull,")).collect::<String>()).unwrap();
        writeln!(out, "const unsigned rt_resume_fn[]={{{}0}};", sites.values().map(|k| format!("{k},")).collect::<String>()).unwrap();
    }
    if let Some(p) = &user {
        // a machine's program: its tables, under its name, and how the machine knows it is the one in memory: the
        // FNV-1a hash of each page of its code, as the file has it (only the code's bytes: rt/microvm-x64/run.c)
        let (lo, hi) = (img.text.iter().map(|t| t.0).min().unwrap_or(0), img.text.iter().map(|t| t.1).max().unwrap_or(0));
        let mut hashes = Vec::new();
        let mut page = lo & !0xFFF;
        while page < hi {
            let mut h: u64 = 0xcbf29ce484222325;
            for a in page.max(lo)..(page + 4096).min(hi) { h = (h ^ u64::from(img.u8(a).unwrap_or(0))).wrapping_mul(0x100000001b3); }
            hashes.push(format!("0x{h:x}ull")); page += 4096;
        }
        writeln!(out, "static const u64 page_hashes[]={{{}}};", hashes.join(",")).unwrap();
        writeln!(out, "u64 pic_delta;").unwrap();
        writeln!(out, "const ProgramDef {p}_program={{\"{p}\",0x{:x}ull,0x{lo:x}ull,0x{hi:x}ull,page_hashes,{},fn_count,fn_addrs,fn_ptrs,rt_resume_count,rt_resume_at,rt_resume_fn,0x{image_low:x}ull,&pic_delta}};", img.entry, hashes.len()).unwrap();
        let names = ["fn_count", "fn_addrs", "fn_ptrs", "rt_resume_count", "rt_resume_at", "rt_resume_fn", "pic_delta"];
        let rename = |s: &str| -> String {
            let b = s.as_bytes(); let mut o = String::with_capacity(s.len() + s.len() / 8); let mut k = 0;
            while k < b.len() {
                let word = k == 0 || !(b[k - 1].is_ascii_alphanumeric() || b[k - 1] == b'_');
                if word && b[k..].starts_with(b"f_") && b.get(k + 2).is_some_and(|c| c.is_ascii_hexdigit()) { o.push_str(&format!("f_{p}_")); k += 2; continue; }
                if word { if let Some(n) = names.iter().find(|n| b[k..].starts_with(n.as_bytes()) && !b.get(k + n.len()).is_some_and(|c| c.is_ascii_alphanumeric() || *c == b'_')) { o.push_str(&format!("{p}_{n}")); k += n.len(); continue; } }
                o.push(b[k] as char); k += 1;
            }
            o
        };
        out = rename(&out);
        for b in bodies.iter_mut().skip(1) { *b = rename(b); }
        decls = rename(&decls);
    }
    // the modules: each image's bytes stay in the user's file; the runtime copies them in and applies relocations
    if user.is_some() {
        // (a machine's program has none of them: its kernel loads it)
    } else if img.machine {
        // where the machine enters the kernel and which top page table it starts on (rt/microvm-x64/run.c)
        let named = |n: &str| img.named.get(n).map(|v| v.0).unwrap_or(0);
        let entry = if named("common_startup_64") != 0 { named("common_startup_64") } else { img.entry };
        writeln!(out, "const u64 rt_machine_entry=0x{entry:x}ull;const u64 rt_machine_pgt=0x{:x}ull;", named("early_top_pgt")).unwrap();
    }
    if user.is_none() {
    writeln!(out, "#include \"modules.h\"").unwrap();
    let mut defs = Vec::new();
    let mut import_slots = Vec::new();
    for (k, (name, m)) in mods.iter().enumerate() {
        // (not the HMI drivers lifted with a DOS program: the program reads them from their own file at run time)
        let blobs: Vec<u64> = dos::BLOBS.lock().unwrap().iter().map(|b| b.0).collect();
        let secs: Vec<String> = m.sections.iter().zip(&m.raw).filter(|((va, _, _), _)| !blobs.contains(va)).map(|((va, d, vs), off)| format!("{{0x{va:x}ull,{off},{},{vs}}}", d.len())).collect();
        writeln!(out, "static const ModuleSection secs_{k}[]={{{}}};", if secs.is_empty() { "{0}".into() } else { secs.join(",") }).unwrap();
        writeln!(out, "static const u64 relocs_{k}[]={{{}0}};", m.relocs.iter().map(|r| format!("0x{r:x}ull,")).collect::<String>()).unwrap();
        let dir = |n: usize| m.dirs.get(n).copied().unwrap_or((0, 0));
        let va = |n: usize| if dir(n).0 != 0 { m.base + dir(n).0 } else { 0 };
        let first_import = import_slots.len();
        for (slot, imp) in &m.imports {
            import_slots.push((*slot, imp.clone(), resolved.get(slot).copied().unwrap_or(0)));
        }
        defs.push(format!(
            "{{\"{}\",0x{:x}ull,0x{:x}ull,0x{:x}ull,{},0x{:x}ull,0x{:x}ull,0x{:x}ull,{},0x{:x}ull,0x{:x}ull,{},secs_{k},{},relocs_{k},{},{},{}}}",
            name.replace('\\', "/"), m.base, m.orig_base, m.size, m.is_dll as u32, m.entry, va(9), va(3), dir(3).1, va(0), m.stack_reserve.max(1 << 20),
            (k >= eager) as u32, secs.len(), m.relocs.len(), first_import, m.imports.len()
        ));
    }
    writeln!(out, "const ModuleDef rt_modules[]={{{}}};const unsigned rt_module_count={};", defs.join(","), mods.len()).unwrap();
    writeln!(out, "const u64 import_base=0x{import_base:x}ull;const unsigned import_count={};", import_slots.len()).unwrap();
    if img.ps5 {
        // a PS5 app: what its relocations hold once the image is at its base (the file has 0 there: RELA)
        writeln!(out, "const u64 rt_reloc_values[]={{{}0}};", mods.iter().flat_map(|(_, m)| m.reloc_values.iter()).map(|v| format!("0x{v:x}ull,")).collect::<String>()).unwrap();
    }
    if img.dos {
        // a DOS app: what its fixups write (address, value, width; the file has 0 there) and where its stack starts
        writeln!(out, "const u32 rt_dos_fixups[]={{{}0}};const unsigned rt_dos_fixup_count={};const u32 rt_dos_stack=0x{:x}u;",
            mods[0].1.dos_fixups.iter().map(|(a, v, w)| format!("0x{a:x},0x{v:x},{w},")).collect::<String>(), mods[0].1.dos_fixups.len(), mods[0].1.dos_stack).unwrap();
        // the HMI drivers lifted with it: home, size, and the first 64 bytes each (dos.rs BLOBS, rt/dos/blob.c)
        let blobs = dos::BLOBS.lock().unwrap();
        writeln!(out, "const u32 rt_dos_blobs[]={{{}0}};const unsigned rt_dos_blob_count={};const unsigned char rt_dos_blob_heads[][64]={{{}{{0}}}};",
            blobs.iter().map(|(h, n, _)| format!("0x{h:x},0x{n:x},")).collect::<String>(), blobs.len(),
            blobs.iter().map(|(_, _, b)| format!("{{{}}},", b.iter().take(64).map(|x| format!("{x}")).collect::<Vec<_>>().join(","))).collect::<String>()).unwrap();
    }
    writeln!(out, "const u64 import_slots[]={{{}0}};", import_slots.iter().map(|(s, _, _)| format!("0x{s:x}ull,")).collect::<String>()).unwrap();
    writeln!(out, "const u64 import_targets[]={{{}0}};", import_slots.iter().map(|(_, _, t)| format!("0x{t:x}ull,")).collect::<String>()).unwrap();
    writeln!(out, "const char*const import_names[]={{{}0}};", import_slots.iter().map(|(_, n, _)| format!("\"{n}\",")).collect::<String>()).unwrap();
    }
    // a part is rewritten only when it changed, so an unchanged part is not compiled again
    let write = |path: &str, text: &str| {
        if std::fs::read(path).map(|old| old != text.as_bytes()).unwrap_or(true) {
            std::fs::write(path, text).expect("write output");
        }
    };
    write(&args[2], &out);
    if stable { write(&std::path::Path::new(&args[2]).with_file_name(&decls_name).to_string_lossy(), &decls); }
    let stem = args[2].strip_suffix(".c").unwrap_or(&args[2]).to_string();
    for k in parts..64 {
        let _ = std::fs::remove_file(format!("{stem}_{k}.c"));
        let _ = std::fs::remove_file(format!("{stem}_{k}.c.o"));
    }
    for (k, b) in bodies.iter().enumerate().skip(1) {
        write(&format!("{stem}_{k}.c"), b);
    }
    // what a build needs to know about the app, for the shell: the guest's width and where its images are
    write(&format!("{stem}.env"), &format!("GUEST_BITS={bits}\nIMAGE_LOW=0x{image_low:x}\nIMAGE_HIGH=0x{image_high:x}\nFIXED_BASE={}\nOS={}\n", u32::from(mods.iter().any(|(_, m)| m.fixed)), if img.machine { "microvm" } else if img.elf { "linux" } else if img.ps5 { "ps5" } else if img.dos { "dos" } else { "windows" }));

    if let Some(found) = &found32 {
        census32(&img, &mods, found, &funcs, &em, resolved.len());
        return;
    }
    let missing: u32 = em.unimpl.values().sum();
    if img.machine {
        eprintln!("lifted {} functions ({} named by the symbols) in a machine's image, {} instructions", entries.len(), img.seeds.len(), total);
    } else if img.elf {
        eprintln!("lifted {} functions ({} named by the symbols and the unwind tables) in a Linux program, {} instructions", entries.len(), img.seeds.len(), total);
    } else {
        eprintln!("lifted {} functions ({} from the exception tables) in {} images, {} instructions, {} imports ({} between the images)", entries.len(), img.pdata.len(), mods.len(), total, img.imports.len(), resolved.len());
    }
    eprintln!("{} jump tables recovered; {} `jmp reg` left as indirect calls (tail calls through pointers, or switches not recognised)", funcs.values().map(|f| f.tables.len()).sum::<usize>(), em.unresolved);
    eprintln!("{} AVX-or-later instructions avx.rs does not handle become traps (the virtual CPU does not report AVX: code that checks CPUID takes its SSE paths)", em.avx);
    eprintln!("not lifted yet, in the other functions: {missing} instructions ({:.2} %)", 100.0 * f64::from(missing) / total.max(1) as f64);
    eprintln!("{} loops count their rounds, in {} functions; {} of them have a call inside (rt/cpu.h AGAIN)", em.again[1], em.again[0], em.again[2]);
    let mut v: Vec<_> = em.unimpl.iter().collect();
    v.sort_by(|a, b| b.1.cmp(a.1));
    for (m, n) in v.iter().take(200) {
        eprintln!("  {n:6}  {m}");
    }
}

/// A machine's program's C with its image's addresses moved by `pic_delta` (see the caller): each hex literal in
/// [lo, hi) not a `case`'s, and the switches on an address (`switch(at)`, a resume point; `switch(t)`, a jump table's
/// target) on the address less it
fn rebase(s: &str, lo: u64, hi: u64) -> String {
    let b = s.as_bytes(); let mut o = String::with_capacity(s.len() + s.len() / 16); let mut k = 0; let mut from = 0;
    while k + 2 < b.len() {
        if b[k] == b'0' && b[k + 1] == b'x' && (k == 0 || !(b[k - 1].is_ascii_alphanumeric() || b[k - 1] == b'_')) {
            let mut e = k + 2; while e < b.len() && b[e].is_ascii_hexdigit() { e += 1; }
            let v = u64::from_str_radix(&s[k + 2..e], 16).ok();
            let ull = s[e..].starts_with("ull");
            let suffix_ok = ull || !(e < b.len() && (b[e].is_ascii_alphanumeric() || b[e] == b'_'));
            if let Some(v) = v.filter(|v| *v >= lo && *v < hi && suffix_ok && !s[..k].ends_with("case ")) {
                o.push_str(&s[from..k]); o.push_str(&format!("(0x{v:x}ull+pic_delta)"));
                k = if ull { e + 3 } else { e }; from = k; continue;
            }
            k = e; continue;
        }
        k += 1;
    }
    o.push_str(&s[from..]);
    o.replace("switch(at)", "switch(at-pic_delta)").replace("switch(t)", "switch(t-pic_delta)")
}

/// The census of a 32-bit app: what was found and how, and what is left.
fn census32(img: &Image, mods: &[(String, Image)], found: &Found, funcs: &BTreeMap<u64, Func>, em: &Emit, between: usize) {
    let debug = std::env::var_os("LIFTER_DEBUG").is_some();
    let total: usize = funcs.values().map(|f| f.insns.len()).sum();
    let mut cover = Cover::new(img);
    for f in funcs.values() {
        cover.add(f);
    }
    let unique = cover.map.iter().filter(|&&b| b == 1).count();
    eprintln!("32-bit app: {} images, {} imports ({} between the images)", mods.len(), img.imports.len(), between);
    let inside: usize = funcs.values().map(|f| f.alts.len()).sum();
    eprintln!("lifted {} functions: {} hard (entry points, exports, call targets), {} soft (code addresses in data and immediates; {} of them by their first bytes in code nothing referred to)",
        found.hard.len() + found.soft.len(), found.hard.len(), found.soft.len(), found.by_pattern);
    eprintln!("  {inside} of the soft entries are inside another function: one more way into its body, {} bodies in all", funcs.len());
    eprintln!("  soft candidates left out: {} inside an instruction of known code, {} that do not decode as code", found.inside, found.not_code);
    eprintln!("{total} instructions lifted, {unique} distinct (the code of a soft entry may also be part of another function)");
    let tables: BTreeSet<u64> = funcs.values().flat_map(|f| f.tables.keys().copied()).collect();
    eprintln!("{} jump tables recovered; {} indirect jumps left unresolved (`jmp reg`, or a table with no bound); {} jumps through a pointer in memory (imports, virtual methods, function pointers: resolved when they run)",
        tables.len(), em.unresolved_at.len(), em.pointer_jumps.len());
    if debug {
        for a in &em.unresolved_at {
            eprintln!("  unresolved: 0x{a:x}");
        }
    }
    // each image, then each of its executable sections: instructions, tables, padding between functions, and the rest
    for (name, m) in mods {
        let within = |a: &u64| *a >= m.base && *a < m.base + m.size;
        eprintln!("{name} (0x{:x}..0x{:x}{}): {} hard and {} soft entries, {} distinct instructions, {} jump tables", m.base, m.base + m.size, if m.fixed { ", not relocatable" } else { "" },
            found.hard.iter().filter(|a| within(a)).count(), found.soft.iter().filter(|a| within(a)).count(),
            (m.base..m.base + m.size).filter(|a| cover.get(*a) == 1).count(), tables.iter().filter(|a| within(a)).count());
        for (k, &(a, e)) in m.text.iter().enumerate() {
            let end = m.sections.iter().find(|s| s.0 == a).map(|s| a + (s.1.len() as u64).min(e - a)).unwrap_or(e);
            let (mut code, mut table, mut pad, mut rest) = (0u64, 0u64, 0u64, 0u64);
            let mut p = a;
            let mut gap_start = None;
            while p < end {
                match cover.get(p) {
                    0 => {
                        let n = img.bytes(p).and_then(|b| padding(img.bits, b, p)).filter(|n| (p + 1..p + n).all(|x| cover.get(x) == 0));
                        match n {
                            Some(n) => { pad += n; p += n; }
                            None => { rest += 1; if gap_start.is_none() { gap_start = Some(p); } p += 1; continue; }
                        }
                    }
                    3 => { table += 1; p += 1; }
                    _ => { code += 1; p += 1; }
                }
                if let Some(g) = gap_start.take() {
                    if debug { eprintln!("  not reached: 0x{g:x}..0x{p:x}"); }
                }
            }
            if let Some(g) = gap_start.filter(|_| debug) {
                eprintln!("  not reached: 0x{g:x}..0x{end:x}");
            }
            let size = (end - a).max(1) as f64;
            eprintln!("  executable section {k} (0x{a:x}..0x{end:x}): {:.2} % instructions, {:.2} % jump tables, {:.2} % padding, {:.2} % not reached ({rest} bytes)",
                100.0 * code as f64 / size, 100.0 * table as f64 / size, 100.0 * pad as f64 / size, 100.0 * rest as f64 / size);
        }
    }
    eprintln!("{} AVX-or-later instructions avx.rs does not handle become traps (the virtual CPU does not report AVX)", em.avx);
    let missing: u32 = em.unimpl.values().sum();
    eprintln!("not lifted, each stops the app if reached: {missing} instructions ({:.2} % of the distinct ones)", 100.0 * f64::from(missing) / unique.max(1) as f64);
    eprintln!("{} loops count their rounds, in {} functions; {} of them have a call inside (rt/cpu.h AGAIN)", em.again[1], em.again[0], em.again[2]);
    let mut v: Vec<_> = em.unimpl.iter().collect();
    v.sort_by(|a, b| b.1.cmp(a.1));
    for (m, n) in v.iter().take(200) {
        eprintln!("  {n:6}  {m}");
    }
}

fn sti(r: Register) -> u32 {
    r as u32 - Register::ST0 as u32
}
fn is_st(i: &Instruction, n: u32) -> bool {
    i.op_kind(n) == OpKind::Register && (Register::ST0 as u32..=Register::ST7 as u32).contains(&(i.op_register(n) as u32))
}
/// An x87 memory operand as a register's value (rt/cpu.h fpx: a double, or for a Linux app 64 bits of precision).
fn fmem(i: &Instruction) -> String {
    use iced_x86::MemorySize as S;
    match i.memory_size() {
        S::Float32 => format!("(fpx)MF32({})", ea(i)),
        S::Float64 => format!("(fpx)MF64({})", ea(i)),
        S::Float80 => format!("f80_load(c,{})", ea(i)),
        S::Int16 => format!("(fpx)(s16)M16({})", ea(i)),
        S::Int32 => format!("(fpx)(s32)M32({})", ea(i)),
        S::Int64 => format!("(fpx)(s64)M64({})", ea(i)),
        _ => format!("(fpx)MF64({})", ea(i)),
    }
}

/// x87 add / sub / mul / div in all their forms. `prec` (32-bit code): the result is rounded to the precision
/// the control word selects.
fn farith(i: &Instruction, prec: bool) -> String {
    let m = i.mnemonic();
    let (dst, src) = if i.op_count() == 1 && i.op_kind(0) == OpKind::Memory {
        ("ST(0)".to_string(), fmem(i))
    } else if i.op_count() == 2 {
        (format!("ST({})", sti(i.op_register(0))), format!("ST({})", sti(i.op_register(1))))
    } else {
        ("ST(1)".to_string(), "ST(0)".to_string())
    };
    let name = format!("{m:?}").to_lowercase();
    let base = name.trim_start_matches('f').trim_start_matches('i').trim_end_matches('p');
    let e = match base { "add" => format!("{dst}+{src}"), "sub" => format!("{dst}-{src}"), "subr" => format!("{src}-{dst}"), "mul" => format!("{dst}*{src}"), "div" => format!("{dst}/{src}"), _ => format!("{src}/{dst}") };
    let pop = if name.ends_with('p') { "fpop(c);" } else { "" };
    if prec {
        format!("{{fpx r=fprec(c,{e});{dst}=r;{pop}}}")
    } else {
        format!("{{fpx r=FXR(c,{e});{dst}=r;{pop}}}") // (FXR: a Linux app's precision control; nothing otherwise)
    }
}

/// Instructions beyond the first slice: atomics, string operations, bit operations, x87, CPUID and more SSE.
fn extra(i: &Instruction, elf: bool, machine: bool) -> Option<String> {
    use Mnemonic as M;
    let m = i.mnemonic();
    let mem0 = i.op_count() > 0 && i.op_kind(0) == OpKind::Memory;
    let bits = if i.op_count() > 0 && matches!(i.op_kind(0), OpKind::Register | OpKind::Memory) { opsize(i, 0) * 8 } else { 64 };
    let xd = || i.op0_register().number();
    // ---- string operations (rep: count in RCX; the direction flag is assumed clear) ----
    let string = |kind: &str, size: usize| -> String {
        let (n, u) = (size, size * 8);
        // the direction flag lives in the function's flags: clear unless this function set it (`std`; the calling
        // conventions keep it clear across calls), so the compiler drops the backward case everywhere else
        let d = format!("(f.df?-{n}ull:{n}ull)");
        let one = match kind {
            "stos" => format!("M{u}(R[RDI])=(u{u})R[0];R[RDI]+={d};"),
            "movs" => format!("M{u}(R[RDI])=M{u}(R[RSI]);R[RDI]+={d};R[RSI]+={d};"),
            "lods" => format!("{}R[RSI]+={d};", wreg(reg_of(size), &format!("M{u}(R[RSI])"))),
            "cmps" => format!("(void)sub{u}(&f,M{u}(R[RSI]),M{u}(R[RDI]),0);R[RDI]+={d};R[RSI]+={d};"),
            _ => format!("(void)sub{u}(&f,(u{u})R[0],M{u}(R[RDI]),0);R[RDI]+={d};"), // scas
        };
        if i.has_rep_prefix() && (kind == "stos" || kind == "movs" || kind == "lods") {
            let slow = format!("while(R[RCX]){{{one}R[RCX]--;}}");
            if machine {
                return slow; // element by element, through the MMU: a fault leaves exact counts
            }
            if kind == "stos" && size == 1 {
                return format!("if(!f.df){{__builtin_memset((void*)GP(R[RDI]),(u8)R[0],R[RCX]);R[RDI]+=R[RCX];R[RCX]=0;}}else{{{slow}}}");
            }
            if kind == "movs" && size == 1 {
                return format!("{{u64 n=R[RCX];if(!f.df&&R[RDI]-R[RSI]>=n){{__builtin_memcpy((void*)GP(R[RDI]),(void*)GP(R[RSI]),n);R[RDI]+=n;R[RSI]+=n;R[RCX]=0;}}else{{{slow}}}}}");
            }
            return slow;
        }
        if i.has_repe_prefix() {
            return format!("while(R[RCX]){{{one}R[RCX]--;if(!f.zf)break;}}");
        }
        if i.has_repne_prefix() {
            return format!("while(R[RCX]){{{one}R[RCX]--;if(f.zf)break;}}");
        }
        one
    };
    let s = match m {
        M::Stosb => string("stos", 1), M::Stosw => string("stos", 2), M::Stosd => string("stos", 4), M::Stosq => string("stos", 8),
        M::Movsb => string("movs", 1), M::Movsw => string("movs", 2), M::Movsq => string("movs", 8),
        M::Lodsb => string("lods", 1), M::Lodsw => string("lods", 2), M::Lodsd => string("lods", 4), M::Lodsq => string("lods", 8),
        M::Cmpsb => string("cmps", 1), M::Cmpsw => string("cmps", 2), M::Cmpsq => string("cmps", 8),
        M::Scasb => string("scas", 1), M::Scasw => string("scas", 2), M::Scasd => string("scas", 4), M::Scasq => string("scas", 8),
        M::Movsd if i.op_kind(0) == OpKind::MemoryESRDI => string("movs", 4),
        M::Cmpsd if i.op_kind(0) == OpKind::MemorySegRSI => string("cmps", 4),
        M::Cld => "f.df=0;".into(),
        M::Std => "f.df=1;".into(),
        // ---- atomics ----
        M::Xchg if mem0 || i.op_kind(1) == OpKind::Memory => {
            let (mn, rn) = if mem0 { (0, 1) } else { (1, 0) };
            let _ = mn;
            format!("{{u{bits} t=LK_exchange_n(ATOM{bits}({}),({}),5);{}}}", ea(i), rreg(i.op_register(rn)), wreg(i.op_register(rn), "t"))
        }
        M::Xadd if mem0 => format!("{{u{bits} b={};u{bits} o=LK_fetch_add(ATOM{bits}({}),b,5);(void)add{bits}(&f,o,b,0);{}}}", rreg(i.op_register(1)), ea(i), wreg(i.op_register(1), "o")),
        M::Xadd => format!("{{u{bits} a={},b={};{}{}}}", rd(i, 0), rd(i, 1), wr(i, 0, &format!("add{bits}(&f,a,b,0)")), wreg(i.op_register(1), "a")),
        M::Cmpxchg => {
            let acc = match bits { 8 => Register::AL, 16 => Register::AX, 32 => Register::EAX, _ => Register::RAX };
            if mem0 {
                format!("{{u{bits} e={},o=e;u8 ok=LK_compare_exchange_n(ATOM{bits}({}),&o,({}),0,5,5);(void)sub{bits}(&f,e,o,0);if(!ok){{{}}}}}", rreg(acc), ea(i), rreg(i.op_register(1)), wreg(acc, "o"))
            } else {
                format!("{{u{bits} e={},o={};(void)sub{bits}(&f,e,o,0);if(f.zf){{{}}}else{{{}}}}}", rreg(acc), rd(i, 0), wr(i, 0, &rd(i, 1)), wreg(acc, "o"))
            }
        }
        // (as a machine's, machine_insn: two halves under the runtime's lock for the 16-byte line, rt/cpu.h X16_LOCK)
        M::Cmpxchg16b => format!("{{u64 x16_={};X16_LOCK(x16_);u64 lo=M64(x16_),hi=M64(x16_+8);f.zf=lo==R[RAX]&&hi==R[RDX];if(f.zf){{MW64(x16_,R[RBX]);MW64(x16_+8,R[RCX]);}}else{{R[RAX]=lo;R[RDX]=hi;}}X16_UNLOCK(x16_);}}", ea(i)),
        M::Add | M::Sub | M::And | M::Or | M::Xor | M::Inc | M::Dec if i.has_lock_prefix() && mem0 => {
            let b = if matches!(m, M::Inc | M::Dec) { "1".to_string() } else { rd(i, 1) };
            let (op, fl) = match m {
                M::Add | M::Inc => ("add", format!("add{bits}(&f,o,b,0)")),
                M::Sub | M::Dec => ("sub", format!("sub{bits}(&f,o,b,0)")),
                M::And => ("and", format!("logic{bits}(&f,o&b)")),
                M::Or => ("or", format!("logic{bits}(&f,o|b)")),
                _ => ("xor", format!("logic{bits}(&f,o^b)")),
            };
            let keep_cf = if matches!(m, M::Inc | M::Dec) { "u8 cf=f.cf;" } else { "" };
            let restore = if matches!(m, M::Inc | M::Dec) { "f.cf=cf;" } else { "" };
            format!("{{u{bits} b=(u{bits}){b};u{bits} o=LK_fetch_{op}(ATOM{bits}({}),b,5);{keep_cf}(void){fl};{restore}}}", ea(i))
        }
        M::Mfence | M::Lfence | M::Sfence => "LK_fence();".into(),
        M::Prefetcht0 | M::Prefetcht1 | M::Prefetcht2 | M::Prefetchnta | M::Prefetchw | M::Wait => String::new(),
        // ---- bit operations ----
        M::Bt | M::Bts | M::Btr | M::Btc => {
            let mask = bits - 1;
            let (addr, bit) = if mem0 && i.op_kind(1) == OpKind::Register {
                // a register bit offset reaches past the operand
                (format!("({}+(u64)((s64){}>>{})*{})", ea(i), rd(i, 1).replace(&format!("(u{bits})"), ""), (bits as f64).log2() as u32, bits / 8), format!("({}&{mask})", rd(i, 1)))
            } else {
                (if mem0 { ea(i) } else { String::new() }, format!("({}&{mask})", rd(i, 1)))
            };
            let new = match m { M::Bts => "v|(1ull<<n)", M::Btr => "v&~(1ull<<n)", M::Btc => "v^(1ull<<n)", _ => "" };
            if mem0 {
                let at = format!("M{bits}({addr})");
                if new.is_empty() {
                    format!("{{u64 n={bit};f.cf=({at}>>n)&1;}}")
                } else if i.has_lock_prefix() {
                    let op = match m { M::Bts => "or", M::Btr => "and", _ => "xor" };
                    let arg = match m { M::Btr => format!("(u{bits})~(1ull<<n)"), _ => format!("(u{bits})(1ull<<n)") };
                    format!("{{u64 n={bit};u{bits} o=LK_fetch_{op}(ATOM{bits}({addr}),{arg},5);f.cf=(o>>n)&1;}}")
                } else {
                    format!("{{u64 n={bit};u{bits} v={at};f.cf=(v>>n)&1;{at}=(u{bits})({new});}}")
                }
            } else {
                let set = if new.is_empty() { String::new() } else { wr(i, 0, &format!("(u{bits})({new})")) };
                format!("{{u64 n={bit};u64 v={};f.cf=(v>>n)&1;{set}}}", rd(i, 0))
            }
        }
        M::Bsf | M::Tzcnt => wr(i, 0, &format!("bsf{bits}(&f,{},{})", rd(i, 0), rd(i, 1))),
        M::Bsr | M::Lzcnt => wr(i, 0, &format!("bsr{bits}(&f,{},{})", rd(i, 0), rd(i, 1))),
        M::Popcnt => wr(i, 0, &format!("popcnt(&f,{})", rd(i, 1))),
        M::Bswap if bits == 64 => wr(i, 0, &format!("__builtin_bswap64({})", rd(i, 0))),
        M::Bswap => wr(i, 0, &format!("__builtin_bswap32({})", rd(i, 0))),
        M::Shld | M::Shrd => {
            let n = if is_imm(i.op_kind(2)) { format!("{}", i.immediate(2) & (if bits == 64 { 63 } else { 31 })) } else { format!("(R[1]&{})", if bits == 64 { 63 } else { 31 }) };
            // at 16 bits the two operands are one 32-bit value, so that a count past 16 (its result undefined) is
            // still a defined C shift
            let (e, cf) = match (m == M::Shld, bits == 16) {
                (true, true) => ("(u16)((((u64)a<<16|b)<<n)>>16)".to_string(), "(((u64)a<<16|b)>>(32-n))&1".to_string()),
                (false, true) => ("(u16)(((u64)b<<16|a)>>n)".into(), "(((u64)b<<16|a)>>(n-1))&1".into()),
                (true, false) => (format!("(u{bits})((a<<n)|((u64)b>>({bits}-n)))"), format!("(a>>({bits}-n))&1")),
                (false, false) => (format!("(u{bits})((a>>n)|((u64)b<<({bits}-n)))"), "(a>>(n-1))&1".into()),
            };
            // OF: the sign changed (the manual's, for a count of 1; undefined for others). A register is written
            // whatever the count: a 32-bit one by 0 still has its upper half cleared
            let flags = format!("(void)logic{bits}(&f,r);f.cf={cf};f.of=((a^r)>>{})&1;", bits - 1);
            if i.op_kind(0) == OpKind::Register {
                format!("{{u{bits} a={},b={};u32 n={n};u{bits} r=a;if(n){{r={e};{flags}}}{}}}", rd(i, 0), rd(i, 1), wr(i, 0, "r"))
            } else {
                format!("{{u{bits} a={},b={};u32 n={n};if(n){{u{bits} r={e};{}{flags}}}}}", rd(i, 0), rd(i, 1), wr(i, 0, "r"))
            }
        }
        M::Sahf => "f.sf=(R[0]>>15)&1;f.zf=(R[0]>>14)&1;f.af=(R[0]>>12)&1;f.pf=(R[0]>>10)&1;f.cf=(R[0]>>8)&1;".into(),
        M::Lahf => "R[0]=(R[0]&~0xFF00ull)|((u64)(f.sf<<7|f.zf<<6|f.af<<4|f.pf<<2|2|f.cf)<<8);".into(),
        M::Clc => "f.cf=0;".into(),
        M::Stc => "f.cf=1;".into(),
        M::Cmc => "f.cf=!f.cf;".into(),
        M::Leave => "R[RSP]=R[RBP];R[RBP]=POP64();".into(),
        M::Cwd => "R[2]=(R[2]&~0xFFFFull)|(u16)((s16)R[0]>>15);".into(),
        M::Cbw => "R[0]=(R[0]&~0xFFFFull)|(u16)(s16)(s8)R[0];".into(),
        M::Mul if bits <= 16 => {
            if bits == 8 { format!("{{u16 p=(u16)(u8)R[0]*{};R[0]=(R[0]&~0xFFFFull)|p;f.cf=f.of=(p>>8)!=0;}}", rd(i, 0)) }
            else { format!("{{u32 p=(u32)(u16)R[0]*{};R[0]=(R[0]&~0xFFFFull)|(u16)p;R[2]=(R[2]&~0xFFFFull)|(p>>16);f.cf=f.of=(p>>16)!=0;}}", rd(i, 0)) }
        }
        M::Imul if i.op_count() == 1 && bits == 32 => format!("{{s64 p=(s64)(s32)R[0]*(s32){};R[0]=(u32)p;R[2]=(u32)(p>>32);f.cf=f.of=p!=(s32)p;}}", rd(i, 0)),
        M::Div if bits == 8 => format!("{{u16 n=(u16)R[0];u8 d={};if((n>>8)>=d)rt_trap(0x{:x});R[0]=(R[0]&~0xFFFFull)|(u16)((n%d)<<8|(u8)(n/d));}}", rd(i, 0), i.ip()),
        M::Div if bits == 16 => format!("{{u32 n=((u32)(u16)R[2]<<16)|(u16)R[0];u16 d={};if((u16)R[2]>=d)rt_trap(0x{:x});R[0]=(R[0]&~0xFFFFull)|(u16)(n/d);R[2]=(R[2]&~0xFFFFull)|(u16)(n%d);}}", rd(i, 0), i.ip()),
        M::Idiv if bits == 8 => format!("{{s16 n=(s16)R[0];s8 d=(s8){};s32 q;if(!d||(q=n/d)!=(s8)q)rt_trap(0x{:x});R[0]=(R[0]&~0xFFFFull)|(u16)((u8)(n%d)<<8|(u8)q);}}", rd(i, 0), i.ip()),
        M::Idiv if bits == 16 => format!("{{s32 n=(s32)(((u32)(u16)R[2]<<16)|(u16)R[0]);s16 d=(s16){};s64 q;if(!d||(q=(s64)n/d)!=(s16)q)rt_trap(0x{:x});R[0]=(R[0]&~0xFFFFull)|(u16)q;R[2]=(R[2]&~0xFFFFull)|(u16)((s64)n%d);}}", rd(i, 0), i.ip()),
        M::Imul if i.op_count() == 1 && bits == 8 => format!("{{s16 p=(s16)(s8)R[0]*(s8){};R[0]=(R[0]&~0xFFFFull)|(u16)p;f.cf=f.of=p!=(s8)p;}}", rd(i, 0)),
        M::Imul if i.op_count() == 1 && bits == 16 => format!("{{s32 p=(s32)(s16)R[0]*(s16){};R[0]=(R[0]&~0xFFFFull)|(u16)p;R[2]=(R[2]&~0xFFFFull)|(u16)(p>>16);f.cf=f.of=p!=(s16)p;}}", rd(i, 0)),
        // ---- the virtual CPU ----
        M::Cpuid => "rt_cpuid(c);".into(),
        M::Rdtsc => "{u64 t=rt_rdtsc();R[0]=(u32)t;R[2]=t>>32;}".into(),
        M::Rdtscp => "{u64 t=rt_rdtsc();R[0]=(u32)t;R[2]=t>>32;R[1]=0;}".into(),
        M::Xgetbv => "R[0]=3;R[2]=0;".into(),
        M::Rdrand | M::Rdseed => format!("{}f.cf=1;f.zf=f.sf=f.of=f.pf=f.af=0;", wr(i, 0, "rt_random64()")),
        M::Int => format!("rt_trap(0x{:x}ull);", i.ip()),
        M::Stmxcsr => format!("M32({})=c->mxcsr;", ea(i)),
        M::Ldmxcsr => format!("c->mxcsr=M32({});", ea(i)),
        // the x87 and SSE state in 512 bytes (rt/cpu.h); FMOD reads MXCSR_MASK from it
        M::Fxsave64 | M::Fxsave => format!("fxsave(c,{});", ea(i)),
        M::Fxrstor64 | M::Fxrstor => format!("fxrstor(c,{});", ea(i)),
        M::Fnstenv | M::Fstenv if i.memory_size().size() == 28 => format!("fstenv(c,{});c->fcw|=0x3F;", ea(i)),
        M::Fldenv if i.memory_size().size() == 28 => format!("fldenv(c,{});", ea(i)),
        M::Fnsave | M::Fsave if i.memory_size().size() == 108 => format!("fsave(c,{});", ea(i)),
        M::Frstor if i.memory_size().size() == 108 => format!("frstor(c,{});", ea(i)),
        M::Fcmovb | M::Fcmove | M::Fcmovbe | M::Fcmovu | M::Fcmovnb | M::Fcmovne | M::Fcmovnbe | M::Fcmovnu => {
            let on = match m { M::Fcmovb => "f.cf", M::Fcmove => "f.zf", M::Fcmovbe => "(f.cf|f.zf)", M::Fcmovu => "f.pf", M::Fcmovnb => "!f.cf", M::Fcmovne => "!f.zf", M::Fcmovnbe => "!(f.cf|f.zf)", _ => "!f.pf" };
            format!("if({on})ST(0)=ST({});", sti(i.op_register(i.op_count() - 1)))
        }
        // ---- x87 ----
        M::Fld if is_st(i, 0) => format!("{{fpx v=ST({});fpush(c,v);}}", sti(i.op_register(0))),
        M::Fld | M::Fild => format!("fpush(c,{});", fmem(i)),
        M::Fld1 => "fpush(c,1.0);".into(),
        M::Fldz => "fpush(c,0.0);".into(),
        M::Fldl2e => "fpush(c,FXC(1.44269504088896340735992468100189214));".into(),
        M::Fldln2 => "fpush(c,FXC(0.693147180559945309417232121458176568));".into(),
        M::Fldl2t => "fpush(c,FXC(3.32192809488736234787031942948939018));".into(),
        M::Fldlg2 => "fpush(c,FXC(0.301029995663981195213738894724493027));".into(),
        M::Fldpi => "fpush(c,FXC(3.14159265358979323846264338327950288));".into(),
        M::Fst | M::Fstp => {
            use iced_x86::MemorySize as S;
            let store = if is_st(i, 0) {
                format!("ST({})=ST(0);", sti(i.op_register(0)))
            } else {
                match i.memory_size() {
                    S::Float32 => format!("MF32({})=(float)ST(0);", ea(i)),
                    S::Float80 => format!("f80_store(c,{},ST(0));", ea(i)),
                    _ => format!("MF64({})=(double)ST(0);", ea(i)),
                }
            };
            format!("{store}{}", if m == M::Fstp { "fpop(c);" } else { "" })
        }
        M::Fist | M::Fistp | M::Fisttp => {
            let b = i.memory_size().size() * 8;
            let v = if m == M::Fisttp { format!("(s64)FX_TRUNC(ST(0))") } else { format!("fist(c,ST(0),{b})") };
            format!("M{b}({})=(u{b}){v};{}", ea(i), if m == M::Fist { "" } else { "fpop(c);" })
        }
        M::Fxch => format!("{{fpx t=ST(0);ST(0)=ST({n});ST({n})=t;}}", n = if i.op_count() > 0 { sti(i.op_register(i.op_count() - 1)) } else { 1 }), // `fxch st(i)` is (st0, sti)
        M::Fadd | M::Faddp | M::Fiadd | M::Fsub | M::Fsubp | M::Fisub | M::Fsubr | M::Fsubrp | M::Fisubr | M::Fmul | M::Fmulp | M::Fimul | M::Fdiv | M::Fdivp | M::Fidiv | M::Fdivr | M::Fdivrp | M::Fidivr => farith(i, false),
        M::Fcom | M::Fcomp | M::Fcompp | M::Fucom | M::Fucomp | M::Fucompp | M::Ficom | M::Ficomp | M::Ftst => {
            let src = if m == M::Ftst { "(fpx)0.0".to_string() } else if i.op_count() > 0 && i.op_kind(0) == OpKind::Memory { fmem(i) } else if i.op_count() > 0 && is_st(i, i.op_count() - 1) { format!("ST({})", sti(i.op_register(i.op_count() - 1))) } else { "ST(1)".into() };
            let pops = match m { M::Fcompp | M::Fucompp => "fpop(c);fpop(c);", M::Fcomp | M::Fucomp | M::Ficomp => "fpop(c);", _ => "" };
            format!("fcom_sw(c,ST(0),{src});{pops}")
        }
        M::Fcomi | M::Fcomip | M::Fucomi | M::Fucomip => format!("fcmpx(&f,ST(0),ST({}));{}", sti(i.op_register(i.op_count() - 1)), if matches!(m, M::Fcomip | M::Fucomip) { "fpop(c);" } else { "" }),
        M::Fnstsw | M::Fstsw => if i.op_kind(0) == OpKind::Register { "R[0]=(R[0]&~0xFFFFull)|fstsw(c);".into() } else { format!("M16({})=fstsw(c);", ea(i)) },
        M::Fnstcw | M::Fstcw => format!("M16({})=c->fcw;", ea(i)),
        M::Fldcw => format!("c->fcw=M16({});", ea(i)),
        M::Fninit | M::Finit => "c->ftop=0;c->fcw=0x37F;c->fsw=0;".into(),
        M::Fnclex | M::Fclex => "c->fsw&=0x7F00;".into(),
        M::Fchs => "ST(0)=-ST(0);".into(),
        M::Fabs => "ST(0)=FX_ABS(ST(0));".into(),
        M::Fsqrt => "ST(0)=FXR(c,FX_SQRT(ST(0)));".into(),
        M::Frndint => "ST(0)=fround(c,ST(0));".into(),
        M::Fscale => "ST(0)=FXR(c,FX_SCALB(ST(0),(int)FX_TRUNC(ST(1))));".into(),
        M::F2xm1 => "ST(0)=expm1(ST(0)*0.6931471805599453);".into(),
        M::Fyl2x => "{double r=(double)ST(1)*log2((double)ST(0));fpop(c);ST(0)=r;}".into(),
        M::Fyl2xp1 => "{double r=(double)ST(1)*log1p((double)ST(0))*1.4426950408889634;fpop(c);ST(0)=r;}".into(),
        M::Fxam => "fxam(c);".into(),
        M::Fprem | M::Fprem1 if elf => format!("fprem(c,{});", u8::from(m == M::Fprem1)), // (exact, as a C library's fmodl needs)
        M::Fprem | M::Fprem1 => "{double q=ST(0)/ST(1);ST(0)=ST(0)-ST(1)*(m_is_prem1?__builtin_rint(q):__builtin_trunc(q));c->fsw&=~0x400;}".replace("m_is_prem1", if m == M::Fprem1 { "1" } else { "0" }),
        M::Ffree => String::new(),
        // ---- more SSE ----
        M::Pinsrq | M::Pinsrd | M::Pinsrb => {
            let (f, n) = match m { M::Pinsrq => ("q", 1), M::Pinsrd => ("d", 3), _ => ("b", 15) };
            let src = if i.op_kind(1) == OpKind::Memory { format!("M{}({})", match m { M::Pinsrq => 64, M::Pinsrd => 32, _ => 8 }, ea(i)) } else { rreg(i.op_register(1)) };
            format!("X[{}].{f}[{}]={src};", xd(), i.immediate(2) & n)
        }
        M::Pextrq | M::Pextrd | M::Pextrb => {
            let (f, n, b) = match m { M::Pextrq => ("q", 1, 64), M::Pextrd => ("d", 3, 32), _ => ("b", 15, 8) };
            let v = format!("X[{}].{f}[{}]", i.op_register(1).number(), i.immediate(2) & n);
            if mem0 { format!("M{b}({})={v};", ea(i)) } else { wreg(i.op_register(0), &v) }
        }
        M::Minsd | M::Maxsd | M::Minss | M::Maxss => {
            let (t, fld) = if matches!(m, M::Minsd | M::Maxsd) { ("f64", "pd") } else { ("f32", "ps") };
            let src = if i.op_kind(1) == OpKind::Register { format!("X[{}].{fld}[0]", i.op_register(1).number()) } else { format!("M{}({})", if t == "f64" { "F64" } else { "F32" }, ea(i)) };
            let op = if matches!(m, M::Minsd | M::Minss) { "<" } else { ">" };
            format!("{{typeof(X[0].{fld}[0]) a=X[{d}].{fld}[0],b={src};X[{d}].{fld}[0]=a{op}b?a:b;}}", d = xd())
        }
        M::Minps | M::Maxps | M::Minpd | M::Maxpd => format!("X[{d}]={}(X[{d}],{});", format!("{m:?}").to_lowercase(), xsrc(i), d = xd()),
        M::Movddup => format!("{{u64 v={};X[{d}].q[0]=v;X[{d}].q[1]=v;}}", if i.op_kind(1) == OpKind::Memory { format!("M64({})", ea(i)) } else { format!("X[{}].q[0]", i.op_register(1).number()) }, d = xd()),
        M::Movhps | M::Movhpd => if mem0 { format!("M64({})=X[{}].q[1];", ea(i), i.op_register(1).number()) } else { format!("X[{}].q[1]=M64({});", xd(), ea(i)) },
        M::Movlps | M::Movlpd => if mem0 { format!("M64({})=X[{}].q[0];", ea(i), i.op_register(1).number()) } else { format!("X[{}].q[0]=M64({});", xd(), ea(i)) },
        M::Movhlps => format!("X[{}].q[0]=X[{}].q[1];", xd(), i.op_register(1).number()),
        M::Shufpd => format!("X[{d}]=shufpd(X[{d}],{},{});", xsrc(i), i.immediate(2), d = xd()),
        M::Pmulhw | M::Pmulhuw | M::Pmaddwd | M::Pmaddubsw | M::Pminsw | M::Pmaxsw | M::Pminub | M::Pmaxub | M::Pminsb | M::Pmaxsb | M::Pminuw | M::Pmaxuw | M::Pminsd | M::Pmaxsd | M::Pminud | M::Pmaxud
        | M::Paddsb | M::Psubsb | M::Paddsw | M::Psubsw | M::Paddusb | M::Psubusb | M::Paddusw | M::Psubusw | M::Pavgb | M::Pavgw | M::Pmulld | M::Psadbw
        | M::Packsswb | M::Packssdw | M::Packusdw | M::Pshufb | M::Pcmpeqq | M::Pcmpgtq
        | M::Phaddw | M::Phaddd | M::Phsubw | M::Phsubd | M::Phaddsw | M::Phsubsw | M::Pmulhrsw | M::Psignb | M::Psignw | M::Psignd => format!("X[{d}]={}(X[{d}],{});", format!("{m:?}").to_lowercase(), xsrc(i), d = xd()),
        M::Pabsb => format!("X[{}]=pabs_b({});", xd(), xsrc(i)),
        M::Pabsw => format!("X[{}]=pabs_w({});", xd(), xsrc(i)),
        M::Pabsd => format!("X[{}]=pabs_d({});", xd(), xsrc(i)),
        M::Palignr => format!("X[{d}]=palignr(X[{d}],{},{});", xsrc(i), i.immediate(2), d = xd()),
        M::Pblendw => format!("X[{d}]=pblendw(X[{d}],{},{});", xsrc(i), i.immediate(2), d = xd()),
        M::Blendps => format!("X[{d}]=blendps(X[{d}],{},{});", xsrc(i), i.immediate(2), d = xd()),
        M::Pblendvb => format!("X[{d}]=pblendvb(X[{d}],{},X[0]);", xsrc(i), d = xd()),
        M::Movshdup | M::Movsldup => format!("X[{}]={}({});", xd(), format!("{m:?}").to_lowercase(), xsrc(i)),
        M::Haddps | M::Haddpd | M::Hsubps | M::Hsubpd | M::Addsubps | M::Addsubpd => format!("X[{d}]={}(X[{d}],{});", format!("{m:?}").to_lowercase(), xsrc(i), d = xd()),
        M::Lddqu => format!("X[{}]={};", xd(), xsrc(i)),
        M::Pclmulqdq => format!("X[{d}]=pclmulqdq(X[{d}],{},{});", xsrc(i), i.immediate(2), d = xd()),
        M::Crc32 => {
            let n = if i.op_kind(1) == OpKind::Memory { i.memory_size().size() } else { i.op_register(1).size() };
            wr(i, 0, &format!("crc32c((u32){},(u64){},{n})", rd(i, 0), rd(i, 1)))
        }
        M::Blendvps | M::Blendvpd => format!("X[{d}]={}(X[{d}],{},X[0]);", format!("{m:?}").to_lowercase(), xsrc(i), d = xd()),
        M::Blendpd => format!("X[{d}]=blendpd(X[{d}],{},{});", xsrc(i), i.immediate(2), d = xd()),
        M::Roundps | M::Roundpd => format!("X[{}]={}({},{});", xd(), format!("{m:?}").to_lowercase(), xsrc(i), i.immediate(2)),
        M::Roundss => {
            let src = if i.op_kind(1) == OpKind::Register { format!("X[{}].ps[0]", i.op_register(1).number()) } else { format!("MF32({})", ea(i)) };
            format!("X[{}].ps[0]=sse_roundf({src},{});", xd(), i.immediate(2))
        }
        M::Roundsd => {
            let src = if i.op_kind(1) == OpKind::Register { format!("X[{}].pd[0]", i.op_register(1).number()) } else { format!("MF64({})", ea(i)) };
            format!("X[{}].pd[0]=sse_round({src},{});", xd(), i.immediate(2))
        }
        M::Pmuldq => format!("X[{d}]=pmuldq(X[{d}],{});", xsrc(i), d = xd()),
        M::Phminposuw => format!("X[{}]=phminposuw({});", xd(), xsrc(i)),
        M::Dpps | M::Dppd => format!("X[{d}]={}(X[{d}],{},{});", format!("{m:?}").to_lowercase(), xsrc(i), i.immediate(2), d = xd()),
        M::Extractps => {
            let v = format!("X[{}].d[{}]", i.op_register(1).number(), i.immediate(2) & 3);
            if mem0 { format!("M32({})={v};", ea(i)) } else { wreg(i.op_register(0), &v) }
        }
        M::Insertps => {
            let imm = i.immediate(2) as u8;
            let (v, imm) = if i.op_kind(1) == OpKind::Register { (format!("X[{}].d[{}]", i.op_register(1).number(), imm >> 6), imm) } else { (format!("M32({})", ea(i)), imm) };
            format!("X[{d}]=insertps(X[{d}],{v},{imm});", d = xd())
        }
        M::Movbe => {
            let bits = if mem0 { i.memory_size().size() * 8 } else { i.op_register(0).size() * 8 };
            let sw = |x: String| match bits { 16 => format!("__builtin_bswap16({x})"), 32 => format!("__builtin_bswap32({x})"), _ => format!("__builtin_bswap64({x})") };
            if mem0 { format!("M{bits}({})={};", ea(i), sw(rreg(i.op_register(1)))) } else { wreg(i.op_register(0), &sw(format!("M{bits}({})", ea(i)))) }
        }
        M::Pmovsxbw | M::Pmovsxbd | M::Pmovsxbq | M::Pmovsxwd | M::Pmovsxwq | M::Pmovsxdq | M::Pmovzxbw | M::Pmovzxbd | M::Pmovzxbq | M::Pmovzxwd | M::Pmovzxwq | M::Pmovzxdq => {
            let src = if i.op_kind(1) == OpKind::Memory { format!("vlow64(M64({}))", ea(i)) } else { format!("X[{}]", i.op_register(1).number()) };
            format!("X[{}]={}({src});", xd(), format!("{m:?}").to_lowercase())
        }
        M::Movmskps => wreg(i.op_register(0), &format!("movmskps(X[{}])", i.op_register(1).number())),
        M::Movmskpd => wreg(i.op_register(0), &format!("movmskpd(X[{}])", i.op_register(1).number())),
        M::Ptest => format!("ptest(&f,X[{}],{});", xd(), xsrc(i)),
        M::Pcmpistri | M::Pcmpestri | M::Pcmpistrm | M::Pcmpestrm => {
            let imm = i.immediate(2) as u8;
            let wide = format!("{:?}", i.code()).contains("64");
            let (la, lb) = if matches!(m, M::Pcmpestri | M::Pcmpestrm) {
                if wide { ("(s64)R[0]".to_string(), "(s64)R[2]".to_string()) } else { ("(s64)(s32)R[0]".to_string(), "(s64)(s32)R[2]".to_string()) }
            } else { ("-1".to_string(), "-1".to_string()) };
            let abs = |x: &str| if x == "-1" { x.to_string() } else { format!("({x}<0?-{x}:{x})") };
            let r = format!("pcmpstr(&f,X[{}],{},{},{},{imm})", xd(), xsrc(i), abs(&la), abs(&lb));
            if matches!(m, M::Pcmpistri | M::Pcmpestri) { format!("{{u32 r={r};R[1]=pcmpstri(r,{imm});}}") } else { format!("{{u32 r={r};X[0]=pcmpstrm(r,{imm});}}") }
        }
        M::Rdsspq | M::Rdsspd => wr(i, 0, "0"), // no shadow stack: reads as 0, as when CET is off
        M::Movntdq | M::Movntps | M::Movntpd | M::Movntdqa => format!("{}=VV({});", xmm_op(i, 0), xmm_op(i, 1)),
        M::Movnti => wr(i, 0, &rd(i, 1)),
        M::Cvttsd2si | M::Cvttss2si | M::Cvtsd2si | M::Cvtss2si => {
            let src = if i.op_kind(1) == OpKind::Register {
                format!("(double)X[{}].{}[0]", i.op_register(1).number(), if matches!(m, M::Cvttsd2si | M::Cvtsd2si) { "pd" } else { "ps" })
            } else if matches!(m, M::Cvttsd2si | M::Cvtsd2si) { format!("MF64({})", ea(i)) } else { format!("(double)MF32({})", ea(i)) };
            let v = if matches!(m, M::Cvtsd2si | M::Cvtss2si) { format!("__builtin_rint({src})") } else { src };
            let b = i.op_register(0).size() * 8;
            wreg(i.op_register(0), &format!("cvt_f2i{b}({v})"))
        }
        M::Cvtdq2ps => format!("{{V s={};__asm__(\"\":\"+r\"(s.d));for(int k=0;k<4;k++)X[{d}].ps[k]=(float)s.sd[k];}}", xsrc(i), d = xd()),
        M::Cvttpd2dq | M::Cvtpd2dq => format!("{{V s={};X[{d}].sd[0]=cvt_f2i32({r}s.pd[0]{e});X[{d}].sd[1]=cvt_f2i32({r}s.pd[1]{e});X[{d}].q[1]=0;}}", xsrc(i), d = xd(), r = if m == M::Cvtpd2dq { "__builtin_rint(" } else { "" }, e = if m == M::Cvtpd2dq { ")" } else { "" }),
        M::Cvttps2dq | M::Cvtps2dq => format!("{{V s={};for(int k=0;k<4;k++)X[{d}].sd[k]=cvt_f2i32({}s.ps[k]{});}}", xsrc(i), if m == M::Cvtps2dq { "__builtin_rintf(" } else { "" }, if m == M::Cvtps2dq { ")" } else { "" }, d = xd()),
        M::Cvtdq2pd => format!("{{V s={};X[{d}].pd[0]=(double)s.sd[0];X[{d}].pd[1]=(double)s.sd[1];}}", if i.op_kind(1) == OpKind::Memory { format!("vlow64(M64({}))", ea(i)) } else { format!("X[{}]", i.op_register(1).number()) }, d = xd()),
        M::Cvtps2pd => format!("{{V s={};X[{d}].pd[0]=(double)s.ps[0];X[{d}].pd[1]=(double)s.ps[1];}}", if i.op_kind(1) == OpKind::Memory { format!("vlow64(M64({}))", ea(i)) } else { format!("X[{}]", i.op_register(1).number()) }, d = xd()),
        M::Cvtpd2ps => format!("{{V s={};V r=vzero();r.ps[0]=(float)s.pd[0];r.ps[1]=(float)s.pd[1];X[{d}]=r;}}", xsrc(i), d = xd()),
        M::Sqrtps => format!("{{V s={};for(int k=0;k<4;k++)X[{d}].ps[k]=__builtin_sqrtf(s.ps[k]);}}", xsrc(i), d = xd()),
        M::Sqrtpd => format!("{{V s={};for(int k=0;k<2;k++)X[{d}].pd[k]=__builtin_sqrt(s.pd[k]);}}", xsrc(i), d = xd()),
        M::Rcpps => format!("{{V s={};for(int k=0;k<4;k++)X[{d}].ps[k]=1.0f/s.ps[k];}}", xsrc(i), d = xd()),
        M::Rsqrtps => format!("{{V s={};for(int k=0;k<4;k++)X[{d}].ps[k]=1.0f/__builtin_sqrtf(s.ps[k]);}}", xsrc(i), d = xd()),
        M::Cmpps | M::Cmppd => {
            let (fld, n, lane) = if m == M::Cmpps { ("ps", 4, "d") } else { ("pd", 2, "q") };
            format!("{{V s={};for(int k=0;k<{n};k++)X[{d}].{lane}[k]=fpred({},X[{d}].{fld}[k],s.{fld}[k])?(typeof(X[0].{lane}[0]))-1:0;}}", xsrc(i), i.immediate(2), d = xd())
        }
        _ => return None,
    };
    Some(s)
}

fn reg_of(size: usize) -> Register {
    match size { 1 => Register::AL, 2 => Register::AX, 4 => Register::EAX, _ => Register::RAX }
}
/// The second operand of a packed SSE instruction: an xmm register or 16 bytes of memory.
fn xsrc(i: &Instruction) -> String {
    xmm_op(i, 1)
}
fn xmm_op(i: &Instruction, n: u32) -> String {
    match i.op_kind(n) {
        OpKind::Register => format!("X[{}]", i.op_register(n).number()),
        _ => format!("MV({})", ea(i)),
    }
}

fn uleb(d: &[u8], at: &mut usize) -> Option<u64> {
    let (mut v, mut sh) = (0u64, 0);
    loop {
        let b = *d.get(*at)?;
        *at += 1;
        v |= u64::from(b & 0x7F) << sh;
        if b & 0x80 == 0 { return Some(v); }
        sh += 7;
        if sh > 63 { return None; }
    }
}
fn encoded(d: &[u8], at: &mut usize, enc: u8) -> Option<u64> {
    let take = |at: &mut usize, n: usize| -> Option<u64> { let b = d.get(*at..*at + n)?; *at += n; let mut x = [0u8; 8]; x[..n].copy_from_slice(b); Some(u64::from_le_bytes(x)) };
    match enc & 0x0F {
        0x00 => take(at, 8),
        0x01 => uleb(d, at),
        0x02 => take(at, 2),
        0x03 => take(at, 4),
        0x04 => take(at, 8),
        0x0A => take(at, 2).map(|v| v as i16 as i64 as u64),
        0x0B => take(at, 4).map(|v| v as i32 as i64 as u64),
        0x0C => take(at, 8),
        _ => None,
    }
}

/// Where exceptions can resume in the function at `entry`, from its language-specific handler data. A catch's
/// continuation may be in a chunk of the function (LF5): the ranges it holds are its family's.
fn landing_pads(img: &Image, entry: u64) -> Vec<u64> {
    let (Some(&info), Some(&end)) = (img.unwind.get(&entry), img.pdata.get(&entry)) else { return vec![] };
    let held = func_ranges(img, entry).unwrap_or_else(|| vec![(entry, end)]);
    let holds = |x: u64| held.iter().any(|&(b, e)| x >= b && x < e);
    let Some(b) = img.bytes(info) else { return vec![] };
    if b.len() < 4 || b[0] >> 3 & 3 == 0 || b[0] >> 3 & 4 != 0 { return vec![]; }
    let count = b[2] as u64;
    let h = info + 4 + 2 * ((count + 1) & !1);
    let ib = img.base_of(entry);
    let Some(handler) = img.u32(h).map(|r| ib + u64::from(r)) else { return vec![] };
    let data = h + 4;
    // MSVC C++ (__CxxFrameHandler3, also behind the /GS check): a catch block is a funclet that returns where
    // the function resumes (`lea rax,[continuation]` before its `ret`); the FuncInfo lists the funclets
    if ["__CxxFrameHandler3", "__GSHandlerCheck_EH"].iter().any(|n| is_import_thunk(img, handler, n)) {
        return msvc_continuations(img, ib, img.u32(data).map(|r| ib + u64::from(r)).unwrap_or(0), &held);
    }
    // FH4 (__CxxFrameHandler4, the default of current MSVC for x64): the compressed FuncInfo4 names each catch's
    // continuations itself; the funclets' own `lea rax,[continuation]` are read as for FH3 too
    if handler_is(img, handler, "__CxxFrameHandler4") {
        let Some(fi) = img.u32(data).map(|r| ib + u64::from(r)) else { return vec![] };
        let Some(f) = fh4(img, ib, fi, entry) else { return vec![] };
        let mut out: Vec<u64> = f.continuations.into_iter().filter(|&x| holds(x)).collect();
        for x in funclet_continuations(img, &f.handlers, &held) { if !out.contains(&x) { out.push(x); } }
        return out;
    }
    // __C_specific_handler (through its import thunk): a scope table; jump targets are the __except blocks
    if is_import_thunk(img, handler, "__C_specific_handler") {
        let n = img.u32(data).unwrap_or(0).min(4096) as u64;
        return (0..n).filter_map(|k| img.u32(data + 4 + 16 * k + 12)).filter(|&j| j != 0).map(|j| ib + u64::from(j)).collect();
    }
    gcc_lsda(img, data, entry, end).unwrap_or_default()
}
/// FH3's FuncInfo (magic, max state, unwind map, try blocks {low, high, catch high, catches, handlers},
/// ...): each handler's funclet, decoded up to its `ret`, gives the continuations it can return.
/// The functions an MSVC throw site's ThrowInfo names (`lea rdx,[ThrowInfo]` before the call to
/// _CxxThrowException): the thrown type's destructor and each catchable type's copy constructor, as image-
/// relative addresses vcruntime calls. ThrowInfo: attributes, destructor, forward compat, catchable type array
/// (count, types); CatchableType: properties, type, displacement (12), size, copy function.
fn throw_info_functions(img: &Image, insns: &BTreeMap<u64, Instruction>, call: &Instruction) -> Vec<u64> {
    let mut out = Vec::new();
    let Some(lea) = insns.range(..call.ip()).rev().take(8).map(|(_, i)| i).find(|i| i.mnemonic() == Mnemonic::Lea && i.op0_register() == Register::RDX && i.is_ip_rel_memory_operand()) else { return out };
    let ti = lea.ip_rel_memory_address();
    let ib = img.base_of(call.ip());
    let mut add = |r: Option<u32>| if let Some(r) = r.filter(|&r| r != 0) { let a = ib + u64::from(r); if img.is_code(a) { out.push(a); } };
    add(img.u32(ti + 4));
    if let Some(cta) = img.u32(ti + 12).filter(|&r| r != 0).map(|r| ib + u64::from(r)) {
        for k in 0..img.u32(cta).unwrap_or(0).min(64) as u64 {
            if let Some(ct) = img.u32(cta + 4 + 4 * k).map(|r| ib + u64::from(r)) { add(img.u32(ct + 24)); }
        }
    }
    out
}
/// The catch funclets FH3's FuncInfo lists for the function at `entry` (vcruntime calls them by address)
fn msvc_funclets(img: &Image, entry: u64) -> Vec<u64> {
    let mut out = Vec::new();
    let (Some(&info), Some(h)) = (img.unwind.get(&entry), unwind_handler(img, entry)) else { return out };
    let Some(b) = img.bytes(info) else { return out };
    let ib = img.base_of(entry);
    let data = info + 4 + 2 * ((b[2] as u64 + 1) & !1) + 4;
    let Some(fi) = img.u32(data).map(|r| ib + u64::from(r)) else { return out };
    if handler_is(img, h, "__CxxFrameHandler4") {
        if let Some(f) = fh4(img, ib, fi, entry) { out.extend(f.actions.into_iter().chain(f.handlers).filter(|&a| img.is_code(a))); }
        return out;
    }
    if !["__CxxFrameHandler3", "__GSHandlerCheck_EH"].iter().any(|n| is_import_thunk(img, h, n)) { return out; }
    if !(0x19930520..=0x19930522).contains(&img.u32(fi).unwrap_or(0)) { return out; }
    // the unwind map's cleanup actions (destructors run while unwinding): {to state, action}
    let (n_state, umap) = (img.u32(fi + 4).unwrap_or(0).min(4096) as u64, ib + u64::from(img.u32(fi + 8).unwrap_or(0)));
    for k in 0..n_state { if let Some(r) = img.u32(umap + 8 * k + 4) { if r != 0 { let a = ib + u64::from(r); if img.is_code(a) { out.push(a); } } } }
    let (n_try, tries) = (img.u32(fi + 12).unwrap_or(0).min(1024) as u64, ib + u64::from(img.u32(fi + 16).unwrap_or(0)));
    for t in 0..n_try {
        let e = tries + 20 * t;
        let (n_catch, handlers) = (img.u32(e + 12).unwrap_or(0).min(64) as u64, ib + u64::from(img.u32(e + 16).unwrap_or(0)));
        for k in 0..n_catch { if let Some(r) = img.u32(handlers + 20 * k + 12) { let a = ib + u64::from(r); if img.is_code(a) { out.push(a); } } }
    }
    out
}
/// MSVC FH4's FuncInfo4 (vcruntime's ehdata4.h), for the function at `entry`: the unwind map's actions (destructor
/// funclets), each catch's funclet and the continuations it lists. Numbers are compressed (the low bits of the first
/// byte say how many bytes: xxxxxxx0 one, xxxxxx01 two, xxxxx011 three, xxxx0111 four, 1111 a 32-bit value after
/// it); displacements of tables and funclets are 32-bit image-relative addresses.
struct Fh4 { actions: Vec<u64>, handlers: Vec<u64>, continuations: Vec<u64> }
fn fh4_unsigned(img: &Image, at: &mut u64) -> Option<u64> {
    let b = img.bytes(*at)?;
    let (len, shift) = match b.first()? & 0x0f { x if x & 1 == 0 => (1, 1), x if x & 3 == 1 => (2, 2), x if x & 7 == 3 => (3, 3), 7 => (4, 4), _ => (5, 0) };
    if b.len() < len { return None; }
    let v = if len == 5 { u64::from(u32::from_le_bytes([b[1], b[2], b[3], b[4]])) } else { (0..len).fold(0u64, |v, k| v | u64::from(b[k]) << (8 * k)) >> shift };
    *at += len as u64;
    Some(v)
}
fn fh4_int(img: &Image, at: &mut u64) -> Option<u32> { let v = img.u32(*at)?; *at += 4; Some(v) }
fn fh4(img: &Image, ib: u64, fi: u64, entry: u64) -> Option<Fh4> {
    let mut at = fi;
    let head = *img.bytes(at)?.first()?; at += 1;
    let (is_catch, separated, bbt, unwind, tries) = (head & 1 != 0, head & 2 != 0, head & 4 != 0, head & 8 != 0, head & 16 != 0);
    let _ = (is_catch, separated);
    if bbt { fh4_unsigned(img, &mut at)?; }
    let umap = if unwind { Some(ib + u64::from(fh4_int(img, &mut at)?)) } else { None };
    let tmap = if tries { Some(ib + u64::from(fh4_int(img, &mut at)?)) } else { None };
    let mut f = Fh4 { actions: vec![], handlers: vec![], continuations: vec![] };
    if let Some(mut u) = umap {
        // {next offset << 2 | type (0 none, 1 destructor of an object, 2 of an object through a pointer, 3 a funclet)}, action, object
        for _ in 0..fh4_unsigned(img, &mut u)?.min(4096) {
            let ty = fh4_unsigned(img, &mut u)? & 3;
            if ty != 0 { f.actions.push(ib + u64::from(fh4_int(img, &mut u)?)); }
            if ty == 1 || ty == 2 { fh4_unsigned(img, &mut u)?; }
        }
    }
    if let Some(mut t) = tmap {
        // {try low, try high, catch high, handler map}; the handler map: {header, adjectives, type, catch object, funclet, continuations}
        for _ in 0..fh4_unsigned(img, &mut t)?.min(1024) {
            for _ in 0..3 { fh4_unsigned(img, &mut t)?; }
            let mut h = ib + u64::from(fh4_int(img, &mut t)?);
            for _ in 0..fh4_unsigned(img, &mut h)?.min(64) {
                let hh = *img.bytes(h)?.first()?; h += 1;
                if hh & 1 != 0 { fh4_unsigned(img, &mut h)?; }       // adjectives
                if hh & 2 != 0 { fh4_int(img, &mut h)?; }            // type descriptor
                if hh & 4 != 0 { fh4_unsigned(img, &mut h)?; }       // catch object's frame offset
                f.handlers.push(ib + u64::from(fh4_int(img, &mut h)?));
                for _ in 0..(hh >> 4 & 3).min(2) {                   // continuations: image-relative, or from the function's start
                    let c = if hh & 8 != 0 { ib + u64::from(fh4_int(img, &mut h)?) } else { entry + fh4_unsigned(img, &mut h)? };
                    f.continuations.push(c);
                }
            }
        }
    }
    Some(f)
}
/// Where catch funclets return to: the `lea rax,[continuation]` before each one's `ret`, inside the ranges the function holds
fn funclet_continuations(img: &Image, funclets: &[u64], held: &[(u64, u64)]) -> Vec<u64> {
    let mut out = Vec::new();
    for &start in funclets {
        let mut ip = start;
        for _ in 0..4096 {
            let Some(b) = img.bytes(ip) else { break };
            let mut d = Decoder::with_ip(64, &b[..b.len().min(16)], ip, DecoderOptions::NONE);
            let i = d.decode();
            if i.is_invalid() { break; }
            if i.mnemonic() == Mnemonic::Lea && i.op0_register() == Register::RAX && i.is_ip_rel_memory_operand() {
                let x = i.ip_rel_memory_address();
                if held.iter().any(|&(b, e)| x >= b && x < e) && !out.contains(&x) { out.push(x); }
            }
            if matches!(i.mnemonic(), Mnemonic::Ret | Mnemonic::Int3) { break; }
            ip = i.next_ip();
        }
    }
    out
}
fn msvc_continuations(img: &Image, ib: u64, info: u64, held: &[(u64, u64)]) -> Vec<u64> {
    let mut out = Vec::new();
    let Some(magic) = img.u32(info) else { return out };
    if !(0x19930520..=0x19930522).contains(&magic) { return out; }
    let (n_try, tries) = (img.u32(info + 12).unwrap_or(0).min(1024) as u64, ib + u64::from(img.u32(info + 16).unwrap_or(0)));
    for t in 0..n_try {
        let e = tries + 20 * t;
        let (n_catch, handlers) = (img.u32(e + 12).unwrap_or(0).min(64) as u64, ib + u64::from(img.u32(e + 16).unwrap_or(0)));
        for k in 0..n_catch {
            let Some(rva) = img.u32(handlers + 20 * k + 12) else { continue };
            let mut ip = ib + u64::from(rva);
            for _ in 0..4096 {
                let Some(b) = img.bytes(ip) else { break };
                let mut d = Decoder::with_ip(64, &b[..b.len().min(16)], ip, DecoderOptions::NONE);
                let i = d.decode();
                if i.is_invalid() { break; }
                if i.mnemonic() == Mnemonic::Lea && i.op0_register() == Register::RAX && i.is_ip_rel_memory_operand() {
                    let x = i.ip_rel_memory_address();
                    if held.iter().any(|&(b, e)| x >= b && x < e) && !out.contains(&x) { out.push(x); }
                }
                if matches!(i.mnemonic(), Mnemonic::Ret | Mnemonic::Int3) { break; }
                ip = i.next_ip();
            }
        }
    }
    out
}
/// The language handler an image's unwind info names for the function at `entry` (a personality routine, or
/// an import thunk to one): the exception dispatcher calls it, so it must be a lifted entry.
/// The exception-table entry whose unwind information chains it to the entry of the function it is part of
/// (UNW_FLAG_CHAININFO): MSVC's chunks of one function, followed to the first. None for an entry not chained.
fn chain_root(img: &Image, entry: u64) -> Option<u64> {
    let mut at = entry;
    for _ in 0..16 {
        let info = *img.unwind.get(&at)?;
        let b = img.bytes(info)?;
        if b.len() < 4 || b[0] >> 3 & 4 == 0 { return (at != entry).then_some(at); }
        let p = info + 4 + 2 * ((b[2] as u64 + 1) & !1);
        at = img.base_of(at) + u64::from(img.u32(p)?);
    }
    None
}
/// The code of the function a chained chunk holding `ip` belongs to, and of all its chunks, decoded by following its
/// flow from the function's entry (no jump tables, no calls followed): where the compare that bounds a table in a
/// cold chunk is, and the `lea` of the image base. Kept by the function's entry.
/// The families of chunks (one function MSVC split): each chained exception-table entry by its root, and each root's
/// ranges, its own first and then its chunks' in address order. Only roots that have an entry of their own. The
/// lift's one merged image (a static: the lifter reads one).
type Families = (BTreeMap<u64, u64>, BTreeMap<u64, Vec<(u64, u64)>>);   // chunk -> root; root -> its ranges
fn families(img: &Image) -> &'static Families {
    static FAMILIES: std::sync::OnceLock<Families> = std::sync::OnceLock::new();
    FAMILIES.get_or_init(|| {
        let mut roots = BTreeMap::new();
        let mut ranges: BTreeMap<u64, Vec<(u64, u64)>> = BTreeMap::new();
        for (&b, &e) in &img.pdata {
            if let Some(r) = chain_root(img, b).filter(|r| img.pdata.contains_key(r) && *r != b) {
                roots.insert(b, r);
                ranges.entry(r).or_default().push((b, e));
            }
        }
        for (r, v) in ranges.iter_mut() { v.insert(0, (*r, img.pdata[r])); }
        (roots, ranges)
    })
}
/// A chained chunk's root (LF5): the chunk is no function of its own, its code is the root's.
fn chunk_root(img: &Image, b: u64) -> Option<u64> {
    families(img).0.get(&b).copied()
}
/// The ranges the function at `entry` holds, its own first: an exception-table entry's, and if it is a family's root
/// or chunk, every range of the family (LF5: a jump between chunks is a `goto`). None for an entry with no
/// exception-table entry (it is cut only by the other entries).
fn func_ranges(img: &Image, entry: u64) -> Option<Vec<(u64, u64)>> {
    let &end = img.pdata.get(&entry)?;
    let (roots, ranges) = families(img);
    let root = roots.get(&entry).copied().unwrap_or(entry);
    match ranges.get(&root) {
        Some(v) => { let mut v = v.clone(); let k = v.iter().position(|&(b, _)| b == entry).unwrap_or(0); v.swap(0, k); Some(v) }
        None => Some(vec![(entry, end)]),
    }
}
fn chunk_context(img: &Image, ip: u64) -> Option<std::sync::Arc<BTreeMap<u64, Instruction>>> {
    static CTX: std::sync::Mutex<BTreeMap<u64, std::sync::Arc<BTreeMap<u64, Instruction>>>> = std::sync::Mutex::new(BTreeMap::new());
    let (roots, ranges) = families(img);
    let (&chunk, &end) = img.pdata.range(..=ip).next_back()?;
    if ip >= end { return None; }
    let root = *roots.get(&chunk)?;
    if let Some(c) = CTX.lock().unwrap().get(&root) { return Some(c.clone()); }
    let family = ranges.get(&root)?;
    let inside = |t: u64| family.iter().any(|&(b, e)| t >= b && t < e);
    let mut insns = BTreeMap::new();
    let mut work = vec![root];
    while let Some(mut at) = work.pop() {
        while inside(at) && !insns.contains_key(&at) && insns.len() < 1 << 18 {
            let Some(bytes) = img.bytes(at) else { break };
            let i = Decoder::with_ip(64, &bytes[..bytes.len().min(16)], at, DecoderOptions::NONE).decode();
            if i.is_invalid() { break; }
            insns.insert(at, i);
            match i.flow_control() {
                FlowControl::Next | FlowControl::Call | FlowControl::IndirectCall => at = i.next_ip(),
                FlowControl::ConditionalBranch => { work.push(i.near_branch_target()); at = i.next_ip(); }
                FlowControl::UnconditionalBranch if is_near(&i) => at = i.near_branch_target(),
                _ => break,
            }
        }
    }
    // and each part swept from its start: the blocks only a jump table reaches (a case of the function's own switch
    // that jumps into the chunk, d3dcompiler_47's at 0x1e8fa) are not found by the flow. MSVC puts the tables after
    // the code: what the sweep decodes there is not reached by any real path, and a block with two ways in has no
    // single path (path_bound)
    for &(b, e) in family {
        let mut at = b;
        while at < e && insns.len() < 1 << 19 {
            if let Some(i) = insns.get(&at) { at = i.next_ip(); continue; }
            let Some(bytes) = img.bytes(at) else { break };
            let i = Decoder::with_ip(64, &bytes[..bytes.len().min(16)], at, DecoderOptions::NONE).decode();
            if i.is_invalid() { break; }
            insns.insert(at, i);
            at = i.next_ip();
        }
    }
    let c = std::sync::Arc::new(insns);
    CTX.lock().unwrap().insert(root, c.clone());
    Some(c)
}
fn unwind_handler(img: &Image, entry: u64) -> Option<u64> {
    let info = *img.unwind.get(&entry)?;
    let b = img.bytes(info)?;
    if b.len() < 4 || b[0] >> 3 & 3 == 0 || b[0] >> 3 & 4 != 0 { return None; }
    let h = info + 4 + 2 * ((b[2] as u64 + 1) & !1);
    img.u32(h).map(|r| img.base_of(entry) + u64::from(r)).filter(|&a| img.is_code(a))
}
/// A frame handler that is `name` or reaches it: the import (thunk or export), or a local function that calls or jumps
/// to it within its first instructions (MSVC's __GSHandlerCheck_EH4, linked into the image, checks the frame's
/// security cookie and then calls __CxxFrameHandler4)
fn handler_is(img: &Image, at: u64, name: &str) -> bool {
    if is_import_thunk(img, at, name) { return true; }
    let mut ip = at;
    for _ in 0..64 {
        let Some(b) = img.bytes(ip) else { return false };
        let mut d = Decoder::with_ip(64, &b[..b.len().min(16)], ip, DecoderOptions::NONE);
        let i = d.decode();
        if i.is_invalid() { return false; }
        if matches!(i.mnemonic(), Mnemonic::Call | Mnemonic::Jmp) && is_near(&i) && is_import_thunk(img, i.near_branch_target(), name) { return true; }
        if matches!(i.mnemonic(), Mnemonic::Ret | Mnemonic::Int3) { return false; }
        ip = i.next_ip();
    }
    false
}
/// `at` is the function `name`: a thunk to its import, or (inside the DLL that has it, as vcruntime has
/// __C_specific_handler) its export
fn is_import_thunk(img: &Image, at: u64, name: &str) -> bool {
    if img.exports.iter().any(|(n, _, a)| *a == at && n == name) { return true; }
    let Some(b) = img.bytes(at) else { return false };
    let mut d = Decoder::with_ip(64, &b[..b.len().min(16)], at, DecoderOptions::NONE);
    let i = d.decode();
    i.mnemonic() == Mnemonic::Jmp && i.is_ip_rel_memory_operand() && img.imports.iter().any(|(slot, n)| *slot == i.ip_rel_memory_address() && n.ends_with(&format!("!{name}")))
}
/// 32-bit: is `at` an import slot of a setjmp, or a thunk (`jmp [slot]`) to one? A call to it returns twice.
fn is_setjmp_slot(img: &Image, slot: u64) -> bool {
    img.imports.iter().any(|(s, n)| *s == slot && ["!_setjmp3", "!_setjmp", "!setjmp"].iter().any(|x| n.ends_with(x)))
}
fn is_setjmp_thunk(img: &Image, at: u64) -> bool {
    let Some(b) = img.bytes(at) else { return false };
    let mut d = Decoder::with_ip(32, &b[..b.len().min(16)], at, DecoderOptions::NONE);
    let i = d.decode();
    i.mnemonic() == Mnemonic::Jmp && i.op0_kind() == OpKind::Memory && i.memory_base() == Register::None && i.memory_index() == Register::None && is_setjmp_slot(img, i.memory_displacement64())
}
/// GCC / LLVM (`.gcc_except_table`, here inline after the personality's RVA): the call-site table's landing pads.
fn gcc_lsda(img: &Image, at: u64, start: u64, end: u64) -> Option<Vec<u64>> {
    let d = img.bytes(at)?;
    let mut p = 0usize;
    let lp_enc = *d.get(p)?;
    p += 1;
    let lpstart = if lp_enc == 0xFF { start } else { encoded(d, &mut p, lp_enc)? };
    let tt_enc = *d.get(p)?;
    p += 1;
    if tt_enc != 0xFF { uleb(d, &mut p)?; }
    let cs_enc = *d.get(p)?;
    p += 1;
    if !matches!(cs_enc, 0x01 | 0x03 | 0x0B | 0x09) { return None; }
    let len = uleb(d, &mut p)? as usize;
    let table_end = p.checked_add(len)?;
    if len > 1 << 20 { return None; }
    let mut pads = Vec::new();
    while p < table_end {
        let s = encoded(d, &mut p, cs_enc)?;
        let l = encoded(d, &mut p, cs_enc)?;
        let lp = encoded(d, &mut p, cs_enc)?;
        uleb(d, &mut p)?;
        if s.checked_add(l)? > end.checked_sub(start)? + 0x100000 { return None; }
        if lp != 0 {
            let pad = lpstart.wrapping_add(lp);
            if !img.is_code(pad) { return None; }
            pads.push(pad);
        }
    }
    if p != table_end { return None; }
    Some(pads)
}

#[cfg(test)]
mod tests {
    use super::*;
    /// Doom's EV_DoFloor (doomgeneric, llvm-mingw, -O2), 0x14001df20..0x14001dffa: `cmp edx,9; setne r13b` on the
    /// switch's index first, its guard `cmp r12d,0xc; ja` later on another copy, the index reloaded from the stack.
    /// The table has 13 entries; taking the first compare read 10, and case 10 (a turbo floor, met in Doom's attract
    /// demos) was not lifted
    #[test]
    fn a_compare_read_by_setcc_is_not_a_jump_tables_guard() {
        let hex = "4157415641554154565755534883ec384189d44889cf4531ed83fa09410f95c541c1e5134181c50000f8ffb8ffffffff48c744242800000000488b1d8052020089d148894c2430660f1f8400000000004889f989c2e836e6000085c00f889e0300004c8b3b89c64889f148c1e10749837c0f680075da4901cfb940000000ba060000004531c089c5e8d33602004989c64889c1e84801010089e84d897768488d0d9bfeffff49894e104589661841c7461c00000000b90100000048894c24284183fc0c778b488b4c2430488d153fea020048630c8a4801d1ffe1";
        let code: Vec<u8> = (0..hex.len()).step_by(2).map(|i| u8::from_str_radix(&hex[i..i + 2], 16).unwrap()).collect();
        let insns: Vec<Instruction> = iced_x86::Decoder::with_ip(64, &code, 0x1_4001_df20, iced_x86::DecoderOptions::NONE).into_iter().collect();
        let load = insns.iter().find(|i| i.mnemonic() == Mnemonic::Movsxd).unwrap();
        assert_eq!(load.ip(), 0x1_4001_dff1);
        let prev: Vec<&Instruction> = insns.iter().rev().filter(|i| i.ip() <= load.ip()).collect();
        assert_eq!(table_bound(&prev, load.ip(), Register::RCX), None, "the setne's compare taken as the bound");
        assert_eq!(guard_bound(&prev, load.ip()), Some(13));
    }
    /// A 32-bit switch whose compare and branch have x87 code between them (MSVC 6, MOHAA's 0x4e78a7..0x4e78fc, written
    /// again here by hand): `cmp eax,5; fild; fsubr; fstp; fld; ja; jmp [eax*4+T]`. The x87 instructions write C1,
    /// which iced lists among the flags; the compare was taken for one no branch reads, and the table had no bound
    #[test]
    fn x87_code_between_a_compare_and_its_branch() {
        let code = [0x83, 0xf8, 0x05, 0xdb, 0x44, 0x24, 0x08, 0xd8, 0xe9, 0xdd, 0xd8, 0xd9, 0x05, 0x00, 0x20, 0x40, 0x00,
            0x0f, 0x87, 0x10, 0x00, 0x00, 0x00, 0xff, 0x24, 0x85, 0x00, 0x30, 0x40, 0x00];
        let insns: Vec<Instruction> = iced_x86::Decoder::with_ip(32, &code, 0x40_1000, iced_x86::DecoderOptions::NONE).into_iter().collect();
        let jmp = insns.last().unwrap();
        assert!(is_table_jump(jmp));
        let prev: Vec<&Instruction> = insns.iter().rev().collect();
        assert_eq!(table_bound(&prev, jmp.ip(), jmp.memory_index().full_register()), Some(6));
    }
}
