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
#[cfg(all(feature = "a64", not(target_family = "wasm")))]
mod a64;
/// Built without the AArch64 front end (the feature a64: Capstone, a C library, is not built for WebAssembly)
#[cfg(not(all(feature = "a64", not(target_family = "wasm"))))]
mod a64 {
    const WHY: &str = "an AArch64 program: this lifter is built without its AArch64 front end (the feature a64; the page's lifter has none)";
    pub fn is_aarch64_elf(d: &[u8]) -> bool { d.len() > 20 && &d[..4] == b"\x7fELF" && d[4] == 2 && u16::from_le_bytes([d[18], d[19]]) == 183 }
    pub fn one_lines(_: &str) -> Result<String, String> { Err(WHY.into()) }
    pub fn lift(_: &std::path::Path, _: &std::path::Path) -> Result<(), String> { Err(WHY.into()) }
}
mod backend;
use backend::{has_loop, local_regs, local_regs_fn, part_bytes, split_body, PIECE};
mod avx;
mod dos;
mod dos16;
mod eh32;
mod ps5;

/// Guest addresses handed out for imports (the IAT slots hold these).
const IMPORT_BASE: u64 = 0x0F80_0000;

// An executable range, less what is random on disk when LIFTER_SKIP=auto: 16 KiB or more of 4 KiB blocks whose bytes
// have over 7.9 bits of entropy each are encrypted or compressed, not code. What runs there is the runtime's
fn push_code(text: &mut Vec<(u64, u64)>, va: u64, vsize: u64, bytes: &[u8]) {
    if std::env::var("LIFTER_SKIP").as_deref() != Ok("auto") { text.push((va, va + vsize)); return; }
    let random: Vec<bool> = bytes.chunks(4096).map(|b| {
        let mut c = [0u32; 256];
        for &x in b { c[x as usize] += 1; }
        b.len() == 4096 && -c.iter().filter(|&&v| v > 0).map(|&v| { let p = f64::from(v) / 4096.0; p * p.log2() }).sum::<f64>() > 7.9
    }).collect();
    let (mut from, mut i) = (va, 0);
    while i < random.len() {
        let mut j = i;
        while j < random.len() && random[j] { j += 1; }
        if j - i >= 4 {
            let (a, b) = (va + 4096 * i as u64, va + 4096 * j as u64);
            eprintln!("0x{a:x}..0x{b:x} is random on disk: left to run time");
            if a > from { text.push((from, a)); }
            from = b;
        }
        i = j.max(i + 1);
    }
    if va + vsize > from { text.push((from, va + vsize)); }
}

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
    /// the immediates and displacements the app's own code writes over, by address (a DOS app's: dos.rs; a 32-bit
    /// Windows app's: written_fields); read from memory
    patched: BTreeSet<u64>,
    /// an ELF: the C library's setjmp (1), sigsetjmp (2) and longjmp (3), by their symbols
    jumps: BTreeMap<u64, u8>,
    /// a 64-bit PE built by Visual C++ (since 2019): the instructions whose loads and stores other threads rely on the
    /// order of (`volatile` and `std::atomic` in its source), by its volatile metadata (volatile_metadata)
    ordered: BTreeSet<u64>,
    /// a PS5 app (ps5.rs): imports from the system's libraries by NID, relocations whose values the image keeps
    ps5: bool,
    /// in a merged view of a 32-bit app: the images (base, end) that are not where they were linked and list their
    /// relocations (pointer_at)
    moved: Vec<(u64, u64)>,
    /// a PS5 app: the value each relocation (`relocs`, in the same order) makes, at the image's base
    reloc_values: Vec<u64>,
    /// a DOS app (dos.rs): an LE program a DOS extender ran; its fixups (address, value, width) and its first stack
    dos: bool,
    dos_fixups: Vec<(u64, u64, u8)>,
    dos_stack: u64,
}

impl Image {
    fn load(data: &[u8]) -> Result<Image, String> {
        if ps5::is_ps5(data) {
            return Image::from_ps5_elf(data);
        }
        if dos::le_start(data).is_some() {
            return Image::from_le(data);
        }
        if data.starts_with(b"\x7fELF") {
            return Image::from_elf(data);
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
                push_code(&mut text, va, vsize, sections.last().map(|s: &(u64, Vec<u8>, u64)| if s.0 == va { &s.1[..] } else { &[] }).unwrap_or(&[]));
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
            fixed: characteristics & 1 != 0, size, is_dll: characteristics & 0x2000 != 0, exports: Vec::new(), ranges: vec![(base, base + size)], elf: false, seeds: Vec::new(), moved: Vec::new(), jumps: BTreeMap::new(), ordered: BTreeSet::new(), ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false, dos_fixups: Vec::new(), dos_stack: 0 };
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
        img.ordered = img.volatile_metadata();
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
                let mut dll = String::from_utf8_lossy(table.name(d.name.get(LE)).map_err(|e| e.to_string())?).to_lowercase();
                if !dll.contains('.') { dll.push_str(".dll"); }   // as Windows' loader does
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
    fn from_elf(data: &[u8]) -> Result<Image, String> {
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
        }
        // (an image in the upper half of the address space is a kernel's: the runtime that ran one was removed)
        if sections.iter().any(|s| s.0 >> 47 != 0) { return Err("a kernel's image: no runtime runs one (docs/folded.md#microvm-removed)".into()); }
        let base = sections.iter().map(|s| s.0).min().ok_or("no loadable segment")? & !0xFFF;
        let size = ((sections.iter().map(|s| s.0 + s.2).max().unwrap() + 0xFFF) & !0xFFF) - base;
        let mut img = Image { bits: 64, base, entry: h.e_entry(en), sections, text, pdata: BTreeMap::new(), unwind: BTreeMap::new(), imports: Vec::new(), relocs: Vec::new(), raw, orig_base: base,
            dirs: Vec::new(), stack_reserve: 8 << 20, fixed: true, size, is_dll: false, exports: Vec::new(), ranges: vec![(base, base + size)], elf: true, seeds: Vec::new(), moved: Vec::new(), jumps: BTreeMap::new(), ordered: BTreeSet::new(), ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false, dos_fixups: Vec::new(), dos_stack: 0 };
        // symbols: functions, and the labels of hand-written assembly (no type)
        for sym in file.symbols() {
            let a = sym.address();
            if !img.is_code(a) || !matches!(sym.kind(), SymbolKind::Text | SymbolKind::Unknown | SymbolKind::Label) { continue; }
            img.seeds.push(a);
            match sym.name().unwrap_or("") {
                "setjmp" | "_setjmp" | "__setjmp" | "___setjmp" => { img.jumps.insert(a, 1); }
                "sigsetjmp" | "__sigsetjmp" => { img.jumps.insert(a, 2); }
                "longjmp" | "_longjmp" | "__longjmp" => { img.jumps.insert(a, 3); }
                _ => {}
            }
        }
        // .eh_frame: each FDE begins a function (what is left of the functions when the symbols are stripped)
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
                    }
                }
                at += 4 + len;
            }
        }
        img.seeds.sort();
        img.seeds.dedup();
        Ok(img)
    }
    /// The word at `at` (in data, or the immediate of a push or mov) may be the pointer `t`. One into an image that was
    /// moved was relocated with it, or it would still hold the address the image was linked at; any other word there is
    /// a number that looks like an address. Images moved to low addresses need it: tables of small numbers hold such
    /// words, and at 0x410000 to 0x7affff so does UTF-16 text (SDL2.dll moved to 0x800000: 46 false entries, and five
    /// functions lost because such an entry one byte before them read over them).
    fn pointer_at(&self, at: u64, t: u64) -> bool {
        !self.moved.iter().any(|&(b, e)| t >= b && t < e) || self.relocated(at)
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
        self.ordered = self.ordered.iter().map(|a| a.wrapping_add(d)).collect();
        self.exports.iter_mut().for_each(|e| mv(&mut e.2));
        self.ranges.iter_mut().for_each(|r| { mv(&mut r.0); mv(&mut r.1) });
        Ok(())
    }
    /// Whether a relocation names `va`: the linker says there is an address there. (`relocs` is sorted once the images are
    /// one, in `lift`.)
    fn relocated(&self, va: u64) -> bool { self.relocs.binary_search(&va).is_ok() }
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
    /// The instructions whose loads and stores must stay in their order for other threads. An x86 CPU shows every
    /// thread's stores in order, so a compiler writes `flag.store(1, std::memory_order_release)` as a plain `mov`: the
    /// code does not say which of its stores are such. Visual C++ says it beside the code (on by default for x64 since
    /// Visual Studio 2019 16.10), for Windows on ARM, whose CPUs reorder them: the load configuration's
    /// VolatileMetadataPointer leads to {size, version, and as RVA and bytes: the instructions' RVAs, the ranges of code
    /// the list covers}. Code outside the ranges, and a program without the list, says nothing: its accesses are plain
    fn volatile_metadata(&self) -> BTreeSet<u64> {
        const POINTER: u64 = 0x100;   // (in IMAGE_LOAD_CONFIG_DIRECTORY64)
        let list = || -> Option<BTreeSet<u64>> {
            let at = self.dirs.get(10).filter(|d| self.bits == 64 && d.0 != 0).map(|d| self.base + d.0)?;
            if u64::from(self.u32(at)?) < POINTER + 8 { return None; }
            let info = u64::from(self.u32(at + POINTER)?) | u64::from(self.u32(at + POINTER + 4)?) << 32;
            if info == 0 || self.u32(info)? < 16 { return None; }
            let (rva, size) = (self.u32(info + 8)?, self.u32(info + 12)?);
            let table = self.bytes(self.base + u64::from(rva)).filter(|b| rva != 0 && b.len() >= size as usize)?;
            Some(table[..size as usize].chunks_exact(4).map(|b| self.base + u64::from(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))).filter(|&a| self.is_code(a)).collect())
        };
        list().unwrap_or_default()
    }
    fn is_code(&self, va: u64) -> bool {
        // LIFTER_SKIP=<lo>-<hi> (hex): what is there on disk is not the code that runs (it is encrypted, say). Nothing
        // is lifted from it, and a call into it is the runtime's
        static SKIP: std::sync::OnceLock<Option<(u64, u64)>> = std::sync::OnceLock::new();
        let skip = SKIP.get_or_init(|| std::env::var("LIFTER_SKIP").ok().and_then(|v| v.split_once('-').and_then(|(a, b)| Some((u64::from_str_radix(a, 16).ok()?, u64::from_str_radix(b, 16).ok()?)))));
        if skip.is_some_and(|(a, b)| va >= a && va < b) { return false; }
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
/// The import slot a `call [slot]` or `jmp [slot]` goes through: its address from the instruction pointer in 64-bit
/// code, the address itself in 32-bit code.
fn import_slot(i: &Instruction) -> Option<u64> {
    if i.op0_kind() != OpKind::Memory { return None; }
    if i.is_ip_rel_memory_operand() { return Some(i.ip_rel_memory_address()); }
    (i.code_size() == CodeSize::Code32 && i.memory_base() == Register::None && i.memory_index() == Register::None && i.segment_prefix() == Register::None).then(|| i.memory_displacement64())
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
            // the branch after it says whether N is in range. A table has an entry: a compare that leaves none is another
            // value's (`cmp eax,-1; je` of what the register held before the index: Metro Exodus's switch at 0x140dd8ad5,
            // whose index is a loop's counter, compared nowhere before the table)
            let n = match after { Some(Mnemonic::Jae) | Some(Mnemonic::Jb) => i.immediate(1), _ => i.immediate(1).wrapping_add(1) };
            if n == 0 { continue; }
            bound = Some(n);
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
/// The flags an instruction writes whatever its operands: iced's modified flags, but none for a shift or rotate
/// whose count is CL or an immediate that masks to 0, which leaves every flag as it was at a count of 0. A loop's
/// `ror r12, cl` before an `sbb` that reads the carry from the round before: taken as a write of CF, the carry was
/// dead there, and the loop that counts its rounds entered its function again without it (AGAIN for AGAIN_F; seq.sh)
fn flags_killed(i: &Instruction) -> u32 {
    use Mnemonic as M;
    if matches!(i.mnemonic(), M::Shl | M::Sal | M::Shr | M::Sar | M::Rol | M::Ror | M::Rcl | M::Rcr | M::Shld | M::Shrd) {
        let n = i.op_count() - 1;
        if i.op_kind(n) == OpKind::Register { return 0; }
        let mask = if opsize(i, 0) == 8 { 63 } else { 31 };
        if is_imm(i.op_kind(n)) && (i.immediate(n) & mask) == 0 { return 0; }
    }
    i.rflags_modified()
}
// whether an instruction writes one of the arithmetic flags (OF SF ZF AF CF PF). iced counts the x87 condition codes
// C0-C3 among an instruction's flags too, and nearly every x87 instruction writes C1: `cmp eax,5; fild ...; fstp ...;
// ja` is still a compare and its branch (MOHAA's switch at 0x4e78fc, whose bound was lost so)
// whether the arithmetic flags may be read at t before all of them are written (a loop's carry, kept from one turn
// to the next): the code from t, up to 64 instructions, through direct jumps; a call ends it (no compiler reads the
// flags a call leaves), anything else (an indirect jump, a return) counts as a read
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
        written |= flags_killed(i) & ALL;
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
            let written = written | (flags_killed(i) & ALL);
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
///
/// `kept`: the constant a register that is not written on that path holds at an address on every path there, if it
/// does (kept_const); None: such a compare bounds nothing.
fn path_bound(insns: &BTreeMap<u64, Instruction>, at: &Instruction, index: Register, kept: Option<&dyn Fn(Register, u64) -> Option<u64>>) -> Option<u64> {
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
                let r = i.op_register(1).full_register();
                match (class.get(&r), kept) { (Some(c), _) => konst.get(c).copied(), (None, Some(k)) => k(r, i.ip()), (None, None) => None } } else { None };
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
/// The constant a register a call does not change (RBX, RBP, RSI, RDI, R12 to R15) holds at `at` in a 64-bit PE
/// function, if it holds the same one on every path from the entry: a forward propagation of that one register over
/// the code of the function and its chained chunks (`code`, decoded from `entry` and swept over each of its ranges,
/// `ranges`). A `mov` of a constant into its 32 or 64 bits sets it; any other write of it or of a part of it (a
/// `pop`, `xchg`, `lea`, arithmetic, a `setcc` of its low byte, a string instruction) leaves it unknown; a call keeps
/// it (the registers taken are the ones a call keeps). The entry starts unknown (the caller's value), and so does an
/// address something outside the function may enter by (outside_entries: an export, a pointer the relocations name,
/// a direct call's target, another function's start).
/// Assumed, and optimistic there: code no branch of the function is seen to reach (a case of a table not resolved
/// yet, or bytes the sweep decoded that are no instructions) starts from what the register holds at the function's
/// jumps through a register or memory, as if nothing outside the function jumped into it. A write anywhere in that
/// code still counts. MSVC keeps a switch's bound so (Rise of the Tomb Raider's bit reader at 0x140bcc900: `mov
/// esi,7` at the entry and again after the blocks that use ESI otherwise, `cmp eax,esi; ja default` in a chained
/// chunk after a join, where no single path leads back to a `mov`).
fn kept_const(img: &Image, code: &BTreeMap<u64, Instruction>, entry: u64, ranges: &[(u64, u64)], r: Register, at: u64) -> Option<u64> {
    if !matches!(r, Register::RBX | Register::RBP | Register::RSI | Register::RDI | Register::R12 | Register::R13 | Register::R14 | Register::R15) { return None; }
    #[derive(Clone, Copy, PartialEq)]
    enum V { Unreached, K(u64), Unknown }
    let join = |a: V, b: V| match (a, b) { (V::Unreached, x) | (x, V::Unreached) => x, (V::K(x), V::K(y)) if x == y => V::K(x), _ => V::Unknown };
    let mut info = InstructionInfoFactory::new();
    // what each instruction makes of the register: None keeps it, Some(v) sets it to v
    let mut sets: BTreeMap<u64, Option<V>> = BTreeMap::new();
    let mut succ: BTreeMap<u64, Vec<u64>> = BTreeMap::new();
    let mut has_pred: BTreeSet<u64> = BTreeSet::new();
    let mut indirect: Vec<u64> = Vec::new();
    for i in code.values() {
        let writes = info.info(i).used_registers().iter().any(|u| u.register().full_register() == r
            && matches!(u.access(), OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite));
        let set = if !writes { None }
            else if i.mnemonic() == Mnemonic::Mov && i.op_kind(0) == OpKind::Register && is_imm(i.op_kind(1)) && i.op0_register().size() >= 4 {
                Some(V::K(if i.op0_register().size() == 4 { i.immediate(1) & 0xFFFF_FFFF } else { i.immediate(1) }))
            } else { Some(V::Unknown) };
        sets.insert(i.ip(), set);
        let mut next = Vec::new();
        match i.flow_control() {
            FlowControl::Next | FlowControl::Call | FlowControl::IndirectCall => next.push(i.next_ip()),
            FlowControl::ConditionalBranch => { next.push(i.next_ip()); if is_near(i) { next.push(i.near_branch_target()); } }
            FlowControl::UnconditionalBranch if is_near(i) => next.push(i.near_branch_target()),
            FlowControl::IndirectBranch => indirect.push(i.ip()),
            _ => {}
        }
        next.retain(|t| code.contains_key(t));
        for &t in &next { has_pred.insert(t); }
        succ.insert(i.ip(), next);
    }
    let out = |a: u64, v: V| sets[&a].unwrap_or(v);
    let outside = outside_entries(img);
    let own_start = |a: u64| ranges.iter().any(|&(b, _)| b == a);
    let orphans: Vec<u64> = code.keys().copied().filter(|a| *a != entry && !has_pred.contains(a)).collect();
    let mut inn: BTreeMap<u64, V> = code.keys().map(|&a| (a, if a == entry || (outside.contains(&a) && !own_start(a)) { V::Unknown } else { V::Unreached })).collect();
    let mut work: Vec<u64> = inn.iter().filter(|(_, v)| **v == V::Unknown).map(|(a, _)| *a).collect();
    let mut steps = 0u32;
    loop {
        while let Some(a) = work.pop() {
            steps += 1;
            if steps > 1 << 22 { return None; }
            let o = out(a, inn[&a]);
            for &t in &succ[&a] { let n = join(inn[&t], o); if n != inn[&t] { inn.insert(t, n); work.push(t); } }
        }
        let ind = indirect.iter().fold(V::Unreached, |v, &a| join(v, out(a, inn[&a])));
        for &a in &orphans { let n = join(inn[&a], ind); if n != inn[&a] { inn.insert(a, n); work.push(a); } }
        if work.is_empty() { break; }
    }
    match inn.get(&at) { Some(V::K(k)) => Some(*k), _ => None }
}
/// The addresses of an image's code that something may enter from elsewhere: its exports, the pointers its
/// relocations name, the targets of its direct calls (a linear sweep), its exception table's function starts. Found
/// once per image.
fn outside_entries(img: &Image) -> std::sync::Arc<BTreeSet<u64>> {
    static CACHE: std::sync::Mutex<Vec<(u64, std::sync::Arc<BTreeSet<u64>>)>> = std::sync::Mutex::new(Vec::new());
    let key = img.text.first().map_or(0, |t| t.0);
    let mut c = CACHE.lock().unwrap();
    if let Some((_, r)) = c.iter().find(|(k, _)| *k == key) { return r.clone(); }
    let mut out: BTreeSet<u64> = img.pdata.keys().copied().collect();
    out.extend(img.exports.iter().map(|e| e.2));
    for &a in &img.relocs {
        let Some(b) = img.bytes(a) else { continue };
        let v = if img.bits == 64 { if b.len() < 8 { continue } u64::from_le_bytes(b[..8].try_into().unwrap()) } else { if b.len() < 4 { continue } u64::from(u32::from_le_bytes(b[..4].try_into().unwrap())) };
        if img.is_code(v) { out.insert(v); }
    }
    for &(lo, hi) in &img.text {
        let Some(b) = img.bytes(lo) else { continue };
        let b = &b[..b.len().min((hi - lo) as usize)];
        let mut d = Decoder::with_ip(img.bits, b, lo, DecoderOptions::NONE);
        let mut i = Instruction::default();
        while d.can_decode() {
            d.decode_out(&mut i);
            if i.flow_control() == FlowControl::Call && is_near(&i) { out.insert(i.near_branch_target()); }
        }
    }
    let r = std::sync::Arc::new(out);
    c.push((key, r.clone()));
    r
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
    if spilled_jump(img, jmp) {
        // each register the function stores in the slot, taken as a jump to it there: the first with a table
        return insns.values().filter(|i| i.mnemonic() == Mnemonic::Mov && i.op0_kind() == OpKind::Memory && i.op1_kind() == OpKind::Register && i.op1_register().size() == 8
            && i.memory_base() == Register::RSP && i.memory_index() == Register::None && i.memory_displacement64() == jmp.memory_displacement64())
            .find_map(|i| {
                let mut at = Instruction::default();
                at.set_code(iced_x86::Code::Jmp_rm64); at.set_op0_kind(OpKind::Register); at.set_op0_register(i.op1_register());
                at.set_len(i.len()); at.set_ip(i.ip());
                jump_table_any(img, insns, &at, range, chunk)
            });
    }
    // the table's base may be set on another path than the closest `lea` before the load (GCC: a loop whose table
    // base is set before it, an error path's `lea` of the same register in between): each in turn, the first
    // whose entries all land in code
    // (a table another function found under a bound is taken before one read here without: see bounded_tables)
    match (0..12).find_map(|nth| jump_table_nth(img, insns, jmp, range, nth, chunk)) {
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
    let own = if nth == 0 { lea_of(base_reg) } else { None };
    let base = if let Some(base) = own { base } else {
        // the nth `lea base,[rip+X]` of the function: those before the load, closest first, then the others
        let mut all: Vec<u64> = insns.range(..load.ip()).rev().map(|(_, i)| i).chain(insns.range(load.ip()..).map(|(_, i)| i))
            .filter(|i| i.mnemonic() == Mnemonic::Lea && i.op0_register().full_register() == base_reg && i.is_ip_rel_memory_operand())
            .map(|i| i.ip_rel_memory_address()).collect();
        // then those of a register the base was copied from (zlib-rs' inflate keeps its table in r10 and in r14 by turns)
        if img.bits == 64 && !img.elf {
            let from: BTreeSet<Register> = insns.values().filter(|i| i.mnemonic() == Mnemonic::Mov && i.op_kind(0) == OpKind::Register && i.op_kind(1) == OpKind::Register && i.op0_register() == base_reg).map(|i| i.op1_register()).collect();
            all.extend(insns.values().filter(|i| i.mnemonic() == Mnemonic::Lea && i.is_ip_rel_memory_operand() && from.contains(&i.op0_register())).map(|i| i.ip_rel_memory_address()));
        }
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
            let nj = path_bound(insns, m, j, None).or_else(|| sim_at(m.ip(), j)).or_else(|| table_bound(&prev, m.ip(), j))
                .or_else(|| own(m)).or_else(|| table_bound_by_jump(insns, m, j, chunk));
            if dbg { eprintln!("  index table's bound: path {:?} own {:?} by jump {:?} sim {:?} order {:?}", path_bound(insns, m, j, None), own(m), table_bound_by_jump(insns, m, j, chunk), sim_at(m.ip(), j), table_bound(&prev, m.ip(), j)); }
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
    let bound = bound.or_else(|| if chunk { path_bound(insns, &load, index, None) } else { None });
    let bound = bound.or_else(|| if in_block { table_bound(&prev_block, load.ip(), index) } else { None }).or(provable).or_else(|| table_bound_by_jump(insns, &load, index, chunk))
        .or_else(|| sim_at(load.ip(), index));
    let bound = bound.or_else(|| table_bound(&prev, load.ip(), index))
        .or_else(|| guard_bound(&prev, load.ip())).or_else(|| path_bound(insns, &load, index, None));
    // Any of these may have taken another value's compare: Metro Exodus's switch at 0x140176df5 has nine cases, and the
    // compares above it said 2, then 23; the one at 0x140b09c81 has twelve, and a branch's compare said 2. Where MSVC put the table right behind its
    // function, the table says its own length: its entries land on instructions between the function's first one and the
    // table, and what follows (padding, the next function's code) does not. It overrules a bound when it is longer,
    // or when the bound runs into what is no code. (Another table of the function right after it is read along: cases
    // that no jump takes.)
    let bound = match bound {
        Some(n) if !img.elf && img.bits == 64 && img.is_base(rebase) && load.memory_index_scale() == 4 && table > jmp.ip() && table - jmp.ip() < 0x1_0000 => {
            let first = insns.keys().next().copied().unwrap_or(jmp.ip());
            let entry = |k: u64| img.u32(table + 4 * k).map(|e| if e == 0 { 0 } else { rebase.wrapping_add(u64::from(e)) });
            let mut own = 0;
            if table - first < 0x4_0000 {
                let starts = sweep_starts(img, first, table);
                for k in 0..1024 {
                    match entry(k) { Some(0) => {} Some(t) if t >= first && t < table && starts.contains(&t) => own = k + 1, _ => break }
                }
            }
            let runs_out = own >= 2 && own < n && entry(own).is_some_and(|t| t != 0 && !img.is_code(t));
            let overrule = own >= 2 && own > n || runs_out;
            if overrule && std::env::var_os("LIFTER_DEBUG").is_some() { eprintln!("table's own length: jmp at 0x{:x}, table 0x{table:x}, {own} entries, not {n}", jmp.ip()); }
            Some(if overrule { own } else { n })
        }
        b => b,
    };
    // last, and only where nothing else bounds the table and no range lets it be read without a bound (so only a
    // table that was left unresolved): a compare against a register the function keeps a constant in (kept_const), on
    // a 64-bit PE whose exception table says where the function starts. Its targets must then be code inside the
    // function's ranges (its exception-table entry's and its chained chunks'), as a table read again must be
    let family = if bound.is_none() && range.is_none() && !img.elf && img.bits == 64 {
        img.pdata.range(..=jmp.ip()).next_back().filter(|(_, &e)| jmp.ip() < e).and_then(|(&chunk, _)| {
            let root = chunk_root(img, chunk).unwrap_or(chunk);
            Some((func_ranges(img, root)?, family_code(img, root)?, root))
        })
    } else { None };
    let bound = bound.or_else(|| family.as_ref().and_then(|(ranges, code, root)| path_bound(insns, &load, index, Some(&|r, at| kept_const(img, code, *root, ranges, r, at)))));
    let kept_ranges = family.as_ref().filter(|_| bound.is_some()).map(|(r, _, _)| r.clone());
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
    // MSVC puts a switch's table right behind its function, `int3` or the next function after it. So a table of offsets
    // from the image base with no bound, a little after its jump, is read while its entries land between the first
    // instruction of the jump's function and the table: the padding, taken against this base, does not. A small function
    // that saves nothing has no exception-table entry, and so no range (Metro Exodus's switches on an enum, 0x1401fd7f4
    // of twelve); one split into chunks has its cases in others (0x140e4b72c)
    let first = insns.keys().next().copied().unwrap_or(jmp.ip());
    let behind = !img.elf && img.bits == 64 && img.is_base(rebase) && load.memory_index_scale() == 4 && table > jmp.ip() && table - jmp.ip() < 0x1_0000 && table - first < 0x4_0000;
    let (lo, hi) = match (unbounded, range) { (false, _) => (0, u64::MAX), (true, _) if behind => (first, table), (true, Some(r)) => r, (true, None) => return None };
    // (a bound found among the instructions before the load may be another compare's: no table reads past the next
    // object either, where Rust's next table starts with entries that land in code too)
    let next_obj = data_refs(img).range(table + 1..).next().copied().unwrap_or(u64::MAX);
    // (and, read with no bound, only where an instruction starts in a sweep of the function: an entry of the next
    // table taken against this base lands mid-instruction, and decoding there split libglycin's real code)
    let starts: Option<BTreeSet<u64>> = (unbounded && !(behind && range.is_none())).then(|| {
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
    // A bound the index's type gives (a byte: 256) is only how far the table may go, read while its entries are code.
    // Past the table's real end the next tables' entries, taken against this base, land in other functions, some
    // mid-instruction (busybox's cmdtxt: 81 entries read for about 25, one inside a `cmp` of expand_one_var, decoded
    // as a far jump). Such a read stops at the first entry outside the function or not where an instruction starts
    // in a sweep of it. The function is its chained chunks too (LF5): MSVC moves a switch's rare cases, often its
    // default, into one.
    let spec = bit_index && !unbounded && range.is_some();
    let parts: Vec<(u64, u64)> = match range {
        Some((a, b)) if spec || extend => {
            let mut v = vec![(a, b)];
            if !img.elf && img.bits == 64 {
                if let Some(f) = img.pdata.range(..=a).next_back().filter(|(_, &e)| a < e).and_then(|(&c, _)| func_ranges(img, chunk_root(img, c).unwrap_or(c))) {
                    v.extend(f.into_iter().filter(|p| *p != (a, b)));
                }
            }
            v
        }
        _ => Vec::new(),
    };
    let in_func = |t: u64| parts.iter().any(|&(a, b)| t >= a && t < b);
    let spec_code = |t: u64| parts.iter().any(|&(a, b)| t >= a && t < b && sweep_starts(img, a, b).contains(&t));
    let mut padded = false;   // (the table ended at the padding after it, short of its bound)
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
            // a hole: MSVC writes offset 0 for a case the source says never comes (`__assume(0)`), in a table of
            // offsets from the image base (Gothic 1 Remake's switch at 0x144846a90: its second of seven). No jump
            // goes there; the entries after it are the table's
            if e == 0 && img.is_base(rebase) { continue; }
            // (LLVM does for one no value of the type has, in a table of offsets from itself: a Rust `match` on an enum)
            if e == 0 && load.mnemonic() == Mnemonic::Movsxd && rebase == table && !img.elf { continue; }
            if load.mnemonic() == Mnemonic::Movsxd { rebase.wrapping_add(e as i32 as i64 as u64) } else { rebase.wrapping_add(u64::from(e)) }
        };
        if out.len() >= 2 && spec && !spec_code(t) { break; }
        if !inside(t) {
            // a table of absolute addresses bounded by a mask (`and eax,0x7f`) may be shorter than the mask says
            // (Lua's 83 opcodes in 128): its entries up to the first that is not code
            if load.memory_index_scale() == 8 && out.len() >= 2 { break; }
            if bit_index && out.len() >= 2 { break; }
            // the bound was another value's compare, and the entry is the padding after the table (MSVC puts its tables
            // behind the function, `int3` after them: Gothic 1 Remake's texture block decoder at 0x144a5dd42, eight
            // modes, the case kept on the stack, and an `and eax,0x3f` of another value before it): the entries
            // before it are the table when each is an instruction of the function
            if out.len() >= 2 && img.is_base(rebase) && t == rebase.wrapping_add(0xcccc_cccc)
                && (all_in_function(img, jmp.ip(), &out) || behind && out.iter().all(|&t| t >= first && t < table)) { padded = true; break; }
            // the same of a table of offsets from itself. Rust's `match` on an enum whose tag says all its cases has no compare
            // that bounds it, and the one before it takes a single case out (Horizon's Definition::clone: `cmp ebp,17h;
            // jne table`, then a table of 23): its entries up to the first that is not an instruction of the function
            if out.len() >= 2 && self_rel && (all_in_function(img, jmp.ip(), &out) || all_behind_leaf(img, jmp.ip(), jmp.next_ip(), &out)) { padded = true; break; }
            if dbg { eprintln!("  entry {k}: 0x{t:x} is no code of the function: no table"); }
            if bound.is_some() { return None; }
            break;
        }
        out.push(t);
    }
    if unbounded && out.len() < 2 { return None; }
    if let Some(r) = &kept_ranges {
        // (every entry up to the bound: a read cut short by the next object the code names is no table either)
        if out.len() as u64 != bound.unwrap_or(0) || !out.iter().all(|&t| img.is_code(t) && r.iter().any(|&(b, e)| t >= b && t < e)) {
            if dbg { eprintln!("  an entry short of the bound or outside the function's ranges: no table"); }
            return None;
        }
        if std::env::var_os("LIFTER_DEBUG").is_some() { eprintln!("table bounded by a register the function keeps a constant in: jmp at 0x{:x}, table 0x{table:x}, {} entries", jmp.ip(), out.len()); }
    }
    if unbounded && std::env::var_os("LIFTER_DEBUG").is_some() { eprintln!("table read without bound: jmp at 0x{:x}, table 0x{table:x}, function 0x{lo:x}..0x{hi:x}: {:x?}", jmp.ip(), out); }
    let sure = !unbounded && !bit_index && !padded;
    if sure && !out.is_empty() && !img.elf { bounded_tables(|m| m.insert(jmp.ip(), out.clone())); }
    (!out.is_empty()).then_some((out, sure))
}

/// The file, of `parts`, of the `n`th piece of the function at `entry` (by_address, in main).
fn file_of(entry: u64, n: usize, parts: usize) -> usize {
    let h = (entry ^ (n as u64) << 48).wrapping_mul(0x9e37_79b9_7f4a_7c15);
    ((h ^ h >> 29).wrapping_mul(0xbf58_476d_1ce4_e5b9) >> 33) as usize % parts
}

/// Whether each of `ts` is where an instruction starts in a sweep of the function `at` is in (64-bit PE: its exception-table
/// entry's code and its chained chunks').
fn all_in_function(img: &Image, at: u64, ts: &[u64]) -> bool {
    if img.elf || img.bits != 64 { return false; }
    let Some((&chunk, _)) = img.pdata.range(..=at).next_back().filter(|(_, &e)| at < e) else { return false };
    let Some(parts) = func_ranges(img, chunk_root(img, chunk).unwrap_or(chunk)) else { return false };
    ts.iter().all(|t| parts.iter().any(|&(a, b)| *t >= a && *t < b && sweep_starts(img, a, b).contains(t)))
}

/// The same for a function that saves nothing and so has no exception-table entry: each of `ts` starts an instruction in a
/// sweep from behind the jump at `at` to the next function that has one, at most 4 KiB on.
fn all_behind_leaf(img: &Image, at: u64, next: u64, ts: &[u64]) -> bool {
    if img.elf || img.bits != 64 || img.pdata.range(..=at).next_back().is_some_and(|(_, &e)| at < e) { return false; }
    let end = img.pdata.range(next..).next().map_or(next + 0x1000, |(&b, _)| b.min(next + 0x1000));
    let starts = sweep_starts(img, next, end);
    ts.iter().all(|t| starts.contains(t))
}

/// Where the instructions of the code from `a` to `b` (at most 1 MiB) start in a sweep of it, up to the first bytes that
/// are none. Kept: a function's tables, and a function decoded again, ask for the same code.
fn sweep_starts(img: &Image, a: u64, b: u64) -> std::sync::Arc<BTreeSet<u64>> {
    static KEPT: std::sync::Mutex<BTreeMap<(u64, u64), std::sync::Arc<BTreeSet<u64>>>> = std::sync::Mutex::new(BTreeMap::new());
    if let Some(s) = KEPT.lock().unwrap().get(&(a, b)) { return s.clone(); }
    let mut set = BTreeSet::new();
    if let Some(by) = img.bytes(a) {
        let by = &by[..by.len().min(b.saturating_sub(a).min(1 << 20) as usize)];
        let mut d = Decoder::with_ip(img.bits, by, a, DecoderOptions::NONE);
        let mut i = Instruction::default();
        while d.can_decode() { d.decode_out(&mut i); if i.is_invalid() { break; } set.insert(i.ip()); }
    }
    let set = std::sync::Arc::new(set);
    KEPT.lock().unwrap().insert((a, b), set.clone());
    set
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
    cut: bool,             // a way in was left out: seen already (a loop), too deep, or out of budget
    open: Option<BTreeSet<u64>>, // the strict walk, for a jump the other leaves open (open_tables32): where control comes from outside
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
            self.cut = true;
            return None;
        }
        if self.open.as_ref().is_some_and(|o| o.contains(&ip)) { return None; }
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
            } else if self.open.is_some() {
                return None; // (strict: a way in that says nothing may bring any value)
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
        let mut kept: Pending = pend.iter().filter_map(|(l, s)| carry(*l).map(|l| (l, s.clone()))).collect();
        // (strict) a compare of what this instruction made from a register says as much of that register: `lea edx,[edi-4];
        // cmp edx,7; ja default; movzx ecx,byte [edi+(X-4)]`, where the index table is read by the other one
        if let Some((from, d)) = self.open.as_ref().and_then(|_| plus(i)) {
            if let Some((_, s)) = pend.iter().find(|(l, _)| Some(*l) == dst) {
                kept.push((Loc::Reg(from), s.iter().map(|v| v - d).collect()));
            }
        }
        let pend = kept;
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

/// `lea R,[S+n]`, `add R,n`, `sub R,n`, `inc R`, `dec R` on 32 bits: the register R was made from, and n.
fn plus(i: &Instruction) -> Option<(Register, i64)> {
    use Mnemonic as M;
    if i.op_count() == 0 || i.op_kind(0) != OpKind::Register || i.op0_register().size() != 4 { return None; }
    let own = i.op0_register().full_register();
    let imm = || is_imm(i.op_kind(1)).then(|| i64::from(i.immediate(1) as u32 as i32));
    match i.mnemonic() {
        M::Lea if i.memory_index() == Register::None && i.memory_base().size() == 4 => Some((i.memory_base().full_register(), i64::from(i.memory_displacement64() as u32 as i32))),
        M::Add => Some((own, imm()?)),
        M::Sub => Some((own, -imm()?)),
        M::Inc => Some((own, 1)),
        M::Dec => Some((own, -1)),
        _ => None,
    }
}
/// The ways to an address of `f` by a branch or a table jump: where it goes -> the instructions that go there.
fn ways_in(f: &Func) -> BTreeMap<u64, Vec<u64>> {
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
    sources
}
/// 32-bit code: the tables of jumps that jump_tables32 leaves open once it finds nothing more in the function `entry`
/// (open_func asks for them). For each its targets, and where its table and its index table start.
/// - the index's values are known on every way in, a compare counting for the register its operand was made from as well
///   (plus). A way in that says nothing, or the function's own start, and the jump stays open;
/// - `movzx I,byte [J+index_table]; jmp [I*4+table]` with no compare: up_to_its_index_table.
/// Every value must lead to an entry that is code (and that the linker names, where it names the table).
fn open_tables32(img: &Image, f: &Func, entry: u64, pending: &[u64]) -> Vec<(u64, Vec<u64>, Vec<u64>)> {
    let debug = std::env::var_os("LIFTER_DEBUG").is_some();
    let sources = ways_in(f);
    let mut outside = f.pads.clone();
    outside.insert(entry);
    let mut out = Vec::new();
    for &ip in pending {
        let jmp = &f.insns[&ip];
        if !is_table_jump(jmp) { continue; }
        let named = img.relocated(jmp.next_ip() - 4);   // (the displacement is the jump's last field)
        let table = jmp.memory_displacement64();
        let case = |k: i64| {
            let at = table.checked_add(4 * u64::try_from(k).ok()?)?;
            img.u32(at).map(u64::from).filter(|&t| img.is_code(t) && (!named || img.relocated(at)))
        };
        let mut v = Values { img, f, sources: &sources, info: InstructionInfoFactory::new(), budget: 3000, seen: BTreeSet::new(), data: Vec::new(), cut: false, open: Some(outside.clone()) };
        let known = v.before(ip, Loc::Reg(jmp.memory_index().full_register()), &Vec::new(), 0);
        let whole = known.filter(|s| !s.is_empty()).and_then(|s| Some((s.iter().map(|&k| case(k)).collect::<Option<Vec<u64>>>()?, *s.first()?, *s.last()?)));
        let (mut targets, from, to) = match whole {
            Some(w) => w,
            None => {
                v.data.clear();
                if sources.contains_key(&ip) || outside.contains(&ip) { continue; }
                let Some(n) = up_to_its_index_table(img, f, jmp, &case) else { continue };
                v.data.push((table + 4 * n as u64, 0));
                ((0..n).filter_map(&case).collect(), 0, n - 1)
            }
        };
        if debug { eprintln!("open table at 0x{ip:x}: entries {from} to {to}"); }
        targets.sort();
        targets.dedup();
        out.push((ip, targets, v.data.iter().map(|d| d.0).chain([table + 4 * from as u64]).collect()));
    }
    out
}
/// A `switch` whose default never comes (`__assume(0)`): no compare, only `movzx I,byte [J+index_table]; jmp [I*4+table]`.
/// Visual C++ puts the index table right behind the table: the table's entries are the words from its start on that are a
/// `case`'s address, in code behind the jump and before the table. They must reach the index table, whose first byte is
/// then one of them. Where the lowest case is not 0 the instruction names a place before the index table (`[J+index_table-4]`
/// for cases from 4 on), so the entries may go on past the place it names.
fn up_to_its_index_table(img: &Image, f: &Func, jmp: &Instruction, case: &dyn Fn(i64) -> Option<u64>) -> Option<i64> {
    let (_, m) = f.insns.range(..jmp.ip()).next_back()?;
    if m.next_ip() != jmp.ip() || m.mnemonic() != Mnemonic::Movzx || m.op_kind(1) != OpKind::Memory || m.memory_size().size() != 1
        || m.op0_register() != jmp.memory_index() || m.segment_prefix() != Register::None { return None; }
    let (table, index) = (jmp.memory_displacement64(), m.memory_displacement64());
    if index <= table || index - table > 4 * 256 { return None; }
    let n = (0..256).take_while(|&k| case(k).is_some_and(|t| t >= jmp.next_ip() && t < table)).count() as i64;
    let end = table + 4 * n as u64;
    (end >= index && i64::from(*img.bytes(end)?.first()?) < n).then_some(n)
}

/// 32-bit code: the targets of the indirect jumps `pending` of `f`, each with the table bytes read for it.
/// - `jmp dword ptr [I*4+table]`: a table of code addresses (Visual C++ puts it after the function), read for
///   the values the index can take; an entry that is no code address is left out (memcpy's LeadVec-4). Where a
///   relocation names the table's address in the jump, the linker names the table's entries as well: one it does not
///   name is left out, and where the first slot read is an entry, the first that is none ends the table (its index's bound
///   was lost: libpng16.dll's png_do_expand compares one register, spills it and jumps by another, 256 entries for 7).
///   A 0 does not: a case the source says never comes. Where the first slot is none, or lies before a jump the read goes
///   on behind, the index's lower bound may be what is lost: what is read starts in the function's code, and an address
///   there (the jump's own, a `push offset f`) says nothing about where the table ends. (Not covered: such a read that starts
///   behind the jump, on an entry of an earlier table of the function. The lower bound would have to be known for that.
///   In a DOS program, whose tables lie before their jumps, the same holds for the entry of any table before this one);
/// - the same behind `movzx I, byte ptr [J+index_table]`: the bound is the index table's;
/// - `jmp reg`: the code addresses the register was loaded with in this function, or the position-independent
///   table LLVM makes (`call $+5; pop R; add R,[I*4+table]; jmp R`).
/// A table whose index has no bound is not trusted and stays an indirect jump.
fn jump_tables32(img: &Image, f: &Func, pending: &[u64]) -> Vec<(u64, Vec<u64>, Vec<(u64, u64)>)> {
    let debug = std::env::var_os("LIFTER_DEBUG").is_some();
    let sources = ways_in(f);
    let mut out = Vec::new();
    for &ip in pending {
        let jmp = &f.insns[&ip];
        let mut v = Values { img, f, sources: &sources, info: InstructionInfoFactory::new(), budget: 3000, seen: BTreeSet::new(), data: Vec::new(), cut: false, open: None };
        let mut targets: Vec<u64> = Vec::new();
        if jmp.op0_kind() == OpKind::Register {
            let s = v.before(ip, Loc::Reg(jmp.op0_register().full_register()), &Vec::new(), 0);
            let Some(s) = s.or_else(|| if img.dos { spaced_cases(f, ip) } else { None }) else { continue };
            if !s.iter().all(|&t| t >= 0 && img.is_code(t as u64)) {
                continue;
            }
            targets.extend(s.iter().map(|&t| t as u64));
        } else if let Some((index, at)) = table_index(img, f, &sources, jmp) {
            let table = jmp.memory_displacement64() as i64;
            let set = v.before(at, Loc::Reg(index), &Vec::new(), 0).or_else(|| {
                // the 64-bit lifter's rule: the closest `cmp I,N` or `and I,mask` before the jump, in address order
                let prev: Vec<&Instruction> = f.insns.range(..=at).rev().take(65).map(|(_, i)| i).collect();
                let n = table_bound(&prev, at, index)?;
                if debug { eprintln!("table at 0x{ip:x}: bound {n} by address order"); }
                Some((0..n.min(MAX_VALUES as u64) as i64).collect())
            });
            // The index counts the rounds of a loop (libunwind's stepWithDwarf: `xor edi,edi`, then each round
            // `cmp edi,8; je`, the jump, `inc edi; cmp edi,9; je`): the way round the loop was left out, and what is
            // left says "0". Then the compare before the jump in address order bounds it, as in 64-bit code.
            let set = match set {
                Some(s) if v.cut && s.iter().all(|&k| k >= 0) => {
                    let prev: Vec<&Instruction> = f.insns.range(..=at).rev().take(65).map(|(_, i)| i).collect();
                    match table_bound(&prev, at, index) {
                        Some(n) if n as usize > s.len() && s.iter().all(|&k| (k as u64) < n) => {
                            if debug { eprintln!("table at 0x{ip:x}: {} values found with a way in left out; bound {n} by address order", s.len()); }
                            Some((0..n.min(MAX_VALUES as u64) as i64).collect())
                        }
                        _ => Some(s),
                    }
                }
                s => s,
            };
            let Some(set) = set.filter(|s| !s.is_empty()) else {
                if debug { eprintln!("table without bound: jmp at 0x{ip:x}"); }
                continue;
            };
            let named = img.relocated(jmp.next_ip() - 4);   // (the displacement is the jump's last field)
            let slot = |k: &i64| (table + 4 * k) as u64 & 0xFFFF_FFFF;
            let (lowest, highest) = (slot(set.first().unwrap()), slot(set.last().unwrap()));
            let mut held: Option<(u64, u64)> = None;   // from the first entry that is one to the last: the table's bytes
            for &k in &set {
                let at = slot(&k);
                let entry = img.u32(at).map(u64::from);
                match entry.filter(|&t| img.is_code(t) && (!named || img.relocated(at))) {
                    Some(t) => { targets.push(t); held = Some((held.map_or(at, |h| h.0), at + 4)); }
                    None => {
                        if debug { eprintln!("table at 0x{ip:x}: entry {k} (0x{at:x}) is no code address"); }
                        let starts = held.is_some_and(|h| h.0 == lowest) && (img.dos || lowest >= jmp.next_ip() || highest < ip);   // (Watcom C puts a table before its jump)
                        if named && starts && entry != Some(0) { break; }
                    }
                }
            }
            v.data.extend(if named { held } else { Some((lowest, highest.wrapping_add(4) & 0xFFFF_FFFF)) });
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
/// Cases of one size, one after the other, with no table (hand-written code: the Build engine's masked column loop,
/// four pixels at a time, a case for each set of them): `shl J8,n; xor R,R; mov R8,J8; add R,first; jmp R`, in one
/// straight line. J8 is a byte, so there are 256 >> n cases, 1 << n bytes apart.
fn spaced_cases(f: &Func, ip: u64) -> Option<BTreeSet<i64>> {
    let reg = f.insns[&ip].op0_register();
    let (mut first, mut index, mut zero) = (None, None, false);
    let mut next = ip;
    for (&at, i) in f.insns.range(..ip).rev().take(12) {
        if at + i.len() as u64 != next || i.flow_control() != FlowControl::Next { return None; }
        next = at;
        let to = if i.op0_kind() == OpKind::Register { i.op0_register() } else { Register::None };
        match (first, index) {
            (None, _) => {
                if i.mnemonic() != Mnemonic::Add || to != reg || i.op1_kind() != OpKind::Immediate32 { return None; }
                first = Some(i.immediate32() as i64);
            }
            (_, None) => {
                if i.mnemonic() != Mnemonic::Mov || !to.is_gpr8() || to.full_register32() != reg || i.op1_kind() != OpKind::Register { return None; }
                if format!("{to:?}").ends_with('H') { return None; }
                index = Some(i.op1_register());
            }
            (Some(first), Some(index)) => {
                if i.mnemonic() == Mnemonic::Xor && to == reg && i.op1_kind() == OpKind::Register && i.op1_register() == reg { zero = true; continue; }
                if to == index && i.mnemonic() == Mnemonic::Shl && is_imm(i.op1_kind()) {
                    let n = i.immediate(1);
                    return (zero && (2..8).contains(&n)).then(|| (0..256 >> n).map(|k| first + (k << n)).collect());
                }
                if to != Register::None && matches!(to.full_register32(), r if r == reg || r == index.full_register32()) { return None; }
            }
        }
    }
    None
}

/// `jmp qword ptr [rsp+N]`: LLVM works out where a `switch` in a loop goes before the loop when its value does not change
/// there, and keeps the address on the stack when it has no register left for it (Horizon's TerrainChunk::update_heightmap).
fn spilled_jump(img: &Image, i: &Instruction) -> bool {
    img.bits == 64 && !img.elf && i.op0_kind() == OpKind::Memory && i.memory_base() == Register::RSP && i.memory_index() == Register::None
}

/// The index of a jump through a table, and where it still holds the entry's number: at the jump, or in a DOS program at
/// the `shl` or `lea` before it that makes 4 times it. Watcom C without optimisation writes `shl I,2; jmp cs:[I+table]`, or `lea R,[I*4]` and
/// `jmp cs:[R+table]`. Between the two is one straight line that leaves the jump's register alone, and a fixup names the table's address.
fn table_index(img: &Image, f: &Func, sources: &BTreeMap<u64, Vec<u64>>, jmp: &Instruction) -> Option<(Register, u64)> {
    if is_table_jump(jmp) { return Some((jmp.memory_index().full_register(), jmp.ip())); }
    let reg = jmp.memory_base();
    if !img.dos || jmp.op0_kind() != OpKind::Memory || !reg.is_gpr32() || jmp.memory_index() != Register::None
        || !matches!(jmp.segment_prefix(), Register::None | Register::CS) || !img.relocated(jmp.next_ip() - 4) { return None; }
    let (mut next, mut info) = (jmp.ip(), InstructionInfoFactory::new());
    for (&at, i) in f.insns.range(..jmp.ip()).rev().take(12) {
        if i.next_ip() != next || i.flow_control() != FlowControl::Next || sources.contains_key(&next) { return None; }
        if i.mnemonic() == Mnemonic::Shl && i.op0_kind() == OpKind::Register && i.op0_register() == reg {
            return (is_imm(i.op_kind(1)) && i.immediate(1) == 2).then(|| (reg.full_register(), at));
        }
        if i.mnemonic() == Mnemonic::Lea && i.op0_register() == reg {
            let times4 = i.memory_base() == Register::None && i.memory_index().is_gpr32() && i.memory_index_scale() == 4 && i.memory_displacement64() == 0;
            return times4.then(|| (i.memory_index().full_register(), at));
        }
        let writes = |a| matches!(a, OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite);
        if info.info(i).used_registers().iter().any(|u| writes(u.access()) && u.register().full_register() == reg.full_register()) { return None; }
        next = at;
    }
    None
}
/// `jmp dword ptr [I*4+table]`: the form of a `switch` in 32-bit code. Watcom C (DOS) writes it with the prefix CS. In a
/// program's own code CS's base is the flat 0 as DS's is. Not in a driver HMI's library loads: there it is where the driver
/// was loaded, so the table's address is an offset from that, no fixup names it, and what is read at it here is no code
/// address: such a jump stays open.
fn is_table_jump(i: &Instruction) -> bool {
    i.op0_kind() == OpKind::Memory && i.memory_base() == Register::None && i.memory_index() != Register::None && i.memory_index_scale() == 4 && matches!(i.segment_prefix(), Register::None | Register::CS)
}

/// Decodes the function at `entry` by following its control flow. `entries` are the entries that cut a function:
/// a jump to one of them leaves this function (it becomes a call). Returns the function, the entries it refers
/// to by a call or a jump (hard ones) and, in 32-bit code, the code addresses it holds as immediates (soft ones).
/// An entry with an exception-table entry holds that range; a family's root (or a chunk something named) holds all of
/// the family's ranges, so a jump between its chunks, and a loop across them, stays a `goto` (LF5).
/// 32-bit Windows programs: code that runs on into the first entry of a table of addresses, behind the jump that reads
/// it, ended before it: in a call that does not return (an assertion's, libpng's png_error). Such a function is decoded
/// again with that known, and so is one that ran into bytes that are no instruction: they may be the table's first.
/// (Not where an index table starts: its lowest value may be unknown, and its start then lies in the function's own code.)
fn decode_func(img: &Image, entry: u64, entries: &BTreeSet<u64>) -> (Func, BTreeSet<u64>, BTreeSet<u64>) {
    let found = decode_until(img, entry, entries, &BTreeSet::new());
    let ends = table_ends(img, &found.0);
    if ends.is_empty() { found } else { decode_until(img, entry, entries, &ends) }
}
/// Where the code of `f` ran on into a table of its own (decode_func).
fn table_ends(img: &Image, f: &Func) -> BTreeSet<u64> {
    let mut ends = BTreeSet::new();
    if img.bits != 32 || img.dos { return ends; }
    for (ip, ts) in &f.tables {
        let Some(jmp) = f.insns.get(ip).filter(|i| is_table_jump(i)) else { continue };
        let first = |a: u64| a >= jmp.next_ip() && a.wrapping_sub(jmp.memory_displacement64()) % 4 == 0 && img.u32(a).is_some_and(|t| ts.contains(&u64::from(t)));
        ends.extend(f.data.iter().map(|d| d.0).filter(|&a| (f.bad || f.insns.contains_key(&a)) && first(a)));
    }
    ends
}
/// decode_func's work: no code is read on into an address of `ends` (a jump there is still followed).
fn decode_until(img: &Image, entry: u64, entries: &BTreeSet<u64>, ends: &BTreeSet<u64>) -> (Func, BTreeSet<u64>, BTreeSet<u64>) {
    decode_rounds(img, entry, entries, ends, &mut None)
}
/// A jump through a table that no rule has answered.
fn has_open_jump(f: &Func) -> bool { f.insns.iter().any(|(ip, i)| is_table_jump(i) && !f.tables.contains_key(ip)) }
/// The function decode_func finds at `entry`, and then what open_tables32 adds to it: the cases of jumps left open, and
/// what they lead to. All of decode_func's stays as it is (its instructions, its tables, the bytes it names as tables'):
/// the new tables name no bytes, they only end the new code that runs into them. None when there is nothing to add, or
/// when the new code runs into bytes that are no instruction.
fn open_func(img: &Image, entry: u64, entries: &BTreeSet<u64>) -> Option<(Func, BTreeSet<u64>, BTreeSet<u64>)> {
    if img.bits != 32 || img.dos { return None; }
    let ends = table_ends(img, &decode_until(img, entry, entries, &BTreeSet::new()).0);
    let mut opened = Some(Opened::Nothing);
    let found = decode_rounds(img, entry, entries, &ends, &mut opened);
    if matches!(opened, Some(Opened::Bad)) && std::env::var_os("LIFTER_DEBUG").is_some() { eprintln!("open tables of 0x{entry:x} put back: their code runs into bytes that are none"); }
    matches!(opened, Some(Opened::Some)).then_some(found)
}
/// What decode_rounds did with the jumps left open, where it is asked to look at them.
enum Opened { Nothing, Some, Bad }
fn decode_rounds(img: &Image, entry: u64, entries: &BTreeSet<u64>, ends: &BTreeSet<u64>, opened: &mut Option<Opened>) -> (Func, BTreeSet<u64>, BTreeSet<u64>) {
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
    // (open_func) once jump_tables32 finds nothing more: the jumps it answered, which are not looked at again, whatever
    // the code found since then would say of them; the tables' bytes and `bad` as they were; where the new tables start
    let mut settled: BTreeSet<u64> = BTreeSet::new();
    let mut first: Option<(Vec<(u64, u64)>, bool)> = None;
    let mut stops: BTreeSet<u64> = BTreeSet::new();
    let mut shared: BTreeMap<u64, Vec<u64>> = BTreeMap::new(); // a table's address -> the jumps through it
    let mut work = vec![entry];
    f.leaders.insert(entry);
    let eh = eh32::eh32(img);
    // 64-bit `jmp reg` whose table was not found when it was decoded: what bounds it may be on a path decoded later
    // (zlib's inflate: `cmp eax,0x3f3f; jne A; mov eax,12; jmp B` decoded first, then A: `add eax,-0x3f34; cmp eax,
    // 0x1f; ja default`, falling into B)
    let mut retry: Vec<u64> = Vec::new();
    // 64-bit PE `jmp reg` whose table was read when it was decoded: read again once the function is (below)
    let mut early: Vec<u64> = Vec::new();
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
    for round in 0..16 {
        while let Some(start) = work.pop() {
            let mut ip = start;
            loop {
                if f.insns.contains_key(&ip) || (ip != start && (ends.contains(&ip) || stops.contains(&ip))) {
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
                        // (the immediate is the instruction's last four bytes)
                        if ins.op_kind(n) == OpKind::Immediate32 && img.is_code(u64::from(ins.immediate32())) && img.pointer_at(ins.next_ip() - 4, u64::from(ins.immediate32())) {
                            refs.insert(u64::from(ins.immediate32()));
                        }
                        // the function's handler thunk (`push offset __ehhandler`) or its scope table
                        // (`mov [ebp-18h], offset table`): where its catch blocks and __except blocks go on is part of
                        // its body though no jump may lead there, and a landing pad (eh32.rs)
                        if ins.op_kind(n) == OpKind::Immediate32 {
                            for t in eh.roots(img, u64::from(ins.immediate32())) {
                                if outside(t) { continue; }
                                f.pads.insert(t);
                                f.leaders.insert(t);
                                work.push(t);
                            }
                        }
                    }
                }
                // a MinGW function with DWARF landing pads (eh32.rs): the unwinder jumps to them, nothing else does
                if m32 { if let Some(p) = eh.dwarf.get(&ip) { for &t in p { if !outside(t) { f.pads.insert(t); f.leaders.insert(t); work.push(t); } } } }
                let next = ins.next_ip();
                match ins.flow_control() {
                    FlowControl::Next => {}
                    FlowControl::Call if ins.mnemonic() == Mnemonic::Syscall => {
                        f.leaders.insert(next); f.rets.insert(next); // the runtime's (rt_syscall): it returns here
                    }
                    FlowControl::Call => {
                        if !m32 {
                            calls.insert(ins.near_branch_target());
                            // 64-bit `call thunk` to a setjmp import, or to one inside the image: a longjmp resumes after the call (rt/msvcrt.c)
                            if SETJMP64.iter().any(|n| is_import_thunk(img, ins.near_branch_target(), n)) || is_own_setjmp64(img, ins.near_branch_target()) { f.pads.insert(next); work.push(next); }
                        } else if is_near(&ins) && ins.near_branch_target() != next {
                            calls.insert(ins.near_branch_target()); // (`call $+5` only pushes its return address)
                            if is_setjmp_thunk(img, ins.near_branch_target()) { f.pads.insert(next); work.push(next); }   // (a longjmp resumes there)
                        }
                        f.leaders.insert(next);
                        f.rets.insert(next);
                        if !m32 { calls.extend(throw_info_functions(img, &f.insns, &ins)); }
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
                        // 64-bit `call [rip+slot]` to a setjmp import: the same
                        if !m32 && ins.is_ip_rel_memory_operand() && img.imports.iter().any(|(slot, n)| *slot == ins.ip_rel_memory_address() && SETJMP64.iter().any(|x| n.rsplit('!').next() == Some(*x))) {
                            f.pads.insert(next);
                            work.push(next);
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
                            let pe = (ins.op0_kind() == OpKind::Register || spilled_jump(img, &ins)) && !img.elf && !img.dos;
                            let found = if ins.op0_kind() == OpKind::Register || pe { jump_table_any(img, &in_piece(&f.insns, own_piece(ip)), &ins, piece(ip).or_else(|| if img.elf { entries.range(entry + 1..).next().map(|&e| (entry, e)) } else { None }), false) }
                                else if img.elf { jump_table_abs64(img, &f.insns, &ins, entry).map(|t| (t, true)) } else { None };
                            match found {
                                // (a table read only while its entries looked like code, in a chunk of a function MSVC
                                // split: the chunk's family may say its bound, below)
                                Some((_, false)) if pe && chunk_context(img, ip).is_some() => retry.push(ip),
                                Some((ts, _)) => { take_table!(ip, ins, ts); if pe { early.push(ip); } }
                                // (PE: tried again once the rest of the function is decoded)
                                None => if pe { retry.push(ip); },
                            }
                        }
                        break;
                    }
                    // a DOS app: `int n` calls DOS, the BIOS or the extender (rt/dos/), which return to the next instruction
                    FlowControl::Interrupt if img.dos && ins.mnemonic() == Mnemonic::Int => { f.leaders.insert(next); }
                    _ => break, // ret, int3, ud2, ...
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
        // 64-bit PE: a table read when its `jmp` was decoded, read again now that the rest of the function is. The
        // compare that bounds it may be on a branch decoded after the jump (GOG's steam_api64, a JSON lexer's MSVC
        // two-level switch: `cmp ecx,0xf5; ja default` on the branch not yet followed, the jump reached first by a
        // `jmp` past it, and the first read took 11 from an older compare of another value). Only a read under a
        // bound a compare gives counts (sure, as above), and only when all its targets are code of the function's
        // own ranges (its exception-table entry's and its chained chunks'): its new targets are added to the old
        if work.is_empty() && !early.is_empty() {
            let mut grew = false;
            for ip in early.clone() {
                let ins = f.insns[&ip];
                // (a sure read is kept for the other chunks of a function MSVC split, bounded_tables: this one leaves
                // what the first read kept, unless its targets are added below. In d3dcompiler_47 a second read that
                // found fewer targets replaced the first's there, and a chunk lifted later lost cases)
                let kept = bounded_tables(|m| m.get(&ip).cloned());
                let read = jump_table_any(img, &in_piece(&f.insns, own_piece(ip)), &ins, piece(ip), false);
                bounded_tables(|m| match &kept { Some(t) => { m.insert(ip, t.clone()); } None => { m.remove(&ip); } });
                let Some((ts, true)) = read else { continue };
                let old = f.tables.get(&ip).cloned().unwrap_or_default();
                let new: Vec<u64> = ts.iter().copied().filter(|t| !old.contains(t)).collect();
                let plausible = |t: &u64| img.is_code(*t) && ranges.as_ref().map_or(true, |r| r.iter().any(|&(b, e)| *t >= b && *t < e));
                if new.is_empty() || !new.iter().all(plausible) { continue; }
                if std::env::var_os("LIFTER_DEBUG").is_some() { eprintln!("table read again: jmp at 0x{ip:x}, {} targets more than the {} read first", new.len(), old.len()); }
                let mut all: Vec<u64> = old;
                all.extend(new);
                if kept.is_some() { bounded_tables(|m| m.insert(ip, all.clone())); }
                take_table!(ip, ins, all);
                grew = true;
            }
            if grew { continue; }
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
            if opened.is_none() || round >= 12 { break; }   // (a few rounds are kept for the code found so)
            if first.is_none() { first = Some((f.data.clone(), std::mem::take(&mut f.bad))); }
            settled.extend(f.tables.keys().copied());
            pending.retain(|ip| !settled.contains(ip));
            for (ip, ts, starts) in open_tables32(img, &f, entry, &pending) {
                for &t in &ts { if outside(t) { calls.insert(t); } else { f.leaders.insert(t); work.push(t); } }
                f.tables.insert(ip, ts);
                settled.insert(ip);
                stops.extend(starts);
                *opened = Some(Opened::Some);
            }
            pending.retain(|ip| !settled.contains(ip));
            if work.is_empty() { break; }
        }
    }
    if let Some((data, bad)) = first {
        if f.bad || !work.is_empty() { *opened = Some(Opened::Bad); }
        f.data = data;
        f.bad |= bad;
    }
    // an address taken is a function's start even when this function's code runs into it: after a call that does
    // not return (`call *__stack_chk_fail@GOT` is decoded as going on, into the next function), the next function's
    // code is decoded as this one's too, and a pointer to it (`lea rax,[rip+f]`, a callback) would find no entry
    // (libharfbuzz's hb_ot_layout_lookup_collect_glyphs)
    calls.extend(taken);
    // 32-bit: a setjmp called through a register (`mov edi, [__imp___setjmp3]` hoisted out of a loop, then `call edi`).
    // In a function that loads a setjmp's import slot into a register, every call through a register may be one.
    if m32 && f.insns.values().any(|i| i.mnemonic() == Mnemonic::Mov && i.op0_kind() == OpKind::Register && i.op1_kind() == OpKind::Memory
        && i.memory_base() == Register::None && i.memory_index() == Register::None && is_setjmp_slot(img, i.memory_displacement64())) {
        let after: Vec<u64> = f.insns.values().filter(|i| i.flow_control() == FlowControl::IndirectCall && i.op0_kind() == OpKind::Register).map(|i| i.next_ip()).collect();
        f.pads.extend(after.into_iter().filter(|a| f.insns.contains_key(a)));
    }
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
    /// the ordered instructions (Image::ordered) that are atomic loads and stores, and those between fences
    in_order: [u32; 2],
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
    /// the fields patched_field has given since the last instruction with one
    static PATCH_READ: std::cell::RefCell<BTreeSet<u64>> = const { std::cell::RefCell::new(BTreeSet::new()) };
}
/// The value of a patched field (PATCH): `size` bytes at `a`, sign-extended to `bits`
fn patched_field(a: u64, size: u64, bits: usize) -> String {
    PATCH_READ.with(|p| p.borrow_mut().insert(a));
    // (+copy_: where a copy of the routine runs, the copy's own field. The function's start sets it: Emit::func)
    // (an HMI driver's: +dos_blob_delta, where the program loaded it: rt/dos/blob.c)
    let d = if dos::BLOBS.lock().unwrap().iter().any(|(h, n, _)| a >= *h && a < h + n) { "dos_blob_delta" } else { "copy_" };
    // (a Windows app's code is where it was lifted from, and nothing copies it: no delta)
    let d = if DOS.with(|x| x.get()) { format!(" + {d}") } else { String::new() };
    let load = match size { 1 => format!("(s8)M8((u32)(0x{a:x}{d}))"), 2 => format!("(s16)M16((u32)(0x{a:x}{d}))"), _ => format!("(s32)M32((u32)(0x{a:x}{d}))") };
    format!("(u{bits})(s{w})({load})", w = bits.max(8 * size as usize))
}
/// A written byte as it is where the instruction runs: in the copy of a routine or a driver, that one's (patched_field)
fn patched_byte(a: u64) -> String { format!("(u8){}", patched_field(a, 1, 8)) }
/// A 32-bit Windows app's self-modifying code: the bytes inside its instructions that its code writes at a fixed
/// address, and how many instructions it writes the first byte of (another instruction, which is not lifted). Thief
/// Gold's texture mappers have placeholders (`and esi,0xdeadbeef`, `shr esi,0xff`) that a set-up routine writes over
/// for each surface
fn written_fields(img: &Image, funcs: &BTreeMap<u64, Func>) -> (BTreeSet<u64>, usize) {
    let (mut to, mut info) = (BTreeSet::new(), InstructionInfoFactory::new());
    for i in funcs.values().flat_map(|f| f.insns.values()) {
        if i.op_count() == 0 || i.op0_kind() != OpKind::Memory || i.memory_base() != Register::None || i.memory_index() != Register::None || i.has_segment_prefix() { continue; }
        let t = i.memory_displacement32() as u64;
        if img.is_code(t) && matches!(info.info(i).op0_access(), OpAccess::Write | OpAccess::ReadWrite) { to.insert(t); }
    }
    let (mut inside, mut first) = (BTreeSet::new(), 0);
    for t in to {
        let own = funcs.range(..=t).next_back().and_then(|(_, f)| f.insns.range(..=t).next_back()).filter(|(_, i)| t < i.next_ip())
            .or_else(|| funcs.values().find_map(|f| f.insns.range(..=t).next_back().filter(|(_, i)| t < i.next_ip())));
        match own { Some((&ip, _)) if ip == t => first += 1, Some(_) => { inside.insert(t); } None => {} }
    }
    (inside, first)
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
    i.code_size() != CodeSize::Code64 // (and of 16-bit code, a real-mode DOS program's: dos16.rs has what differs there)
}

fn gpr(r: Register) -> usize {
    r.full_register().number()
}
fn high8(r: Register) -> bool {
    matches!(r, Register::AH | Register::CH | Register::DH | Register::BH)
}
/// A `mov` to or from memory with a DS prefix, in 64-bit code: an atomic load or store of a program built to be lifted.
/// The prefix does nothing there and no compiler writes it on a `mov`, so a program whose compiler keeps no list of its
/// ordered instructions (Image::volatile_metadata) can mark them: docs/spec/platforms/windows.md, "Order between threads"
fn marked_mov(i: &Instruction) -> bool {
    i.code_size() == CodeSize::Code64 && i.segment_prefix() == Register::DS && i.mnemonic() == Mnemonic::Mov
        && (i.op0_kind() == OpKind::Memory || i.op1_kind() == OpKind::Memory)
}
thread_local! {
    /// Set when rreg or wreg is handed an operand that is not a register: an emitter that forgot an instruction's
    /// memory form (`pextrw $0, %xmm6, m16` once wrote AL). insn() then makes the instruction a stop.
    static NOT_A_REGISTER: std::cell::Cell<bool> = const { std::cell::Cell::new(false) };
    /// The instruction is in the image's list of ordered ones (Image::ordered): rd and wr write its loads and stores as
    /// MA and MR (rt/cpu.h)
    static ORDERED: std::cell::Cell<bool> = const { std::cell::Cell::new(false) };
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
    // 16-bit addressing (prefix 67h): the sum wraps at 64 KiB. (Of 16-bit code, a lone displacement read from memory too)
    let a16 = b.size() == 2 || x.size() == 2 || (i.code_size() == CodeSize::Code16 && b == Register::None && x == Register::None && i.memory_displ_size() == 2 && PATCH.with(|p| p.get())[0] != 0);
    // (a DOS app's LEA: an offset, no segment's base, whatever DS-based code adds to its memory operands)
    let real = if i.code_size() == CodeSize::Code16 { dos16::segment(i) } else { String::new() };
    let seg = if i.code_size() == CodeSize::Code16 { real.as_str() } else if DOS.with(|d| d.get()) { if i.mnemonic() == Mnemonic::Lea { "" } else { dos_seg(i) } } else { match i.segment_prefix() {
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
        write!(s, "{}{}", if s.is_empty() { "" } else { "+" }, if i.code_size() == CodeSize::Code16 { dos16::patched(pd, pds, 32) } else { patched_field(pd, pds, 32) }).unwrap();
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
    if is32(i) {
        return ea32(i);
    }
    if i.is_ip_rel_memory_operand() {
        return format!("0x{:x}ull", i.ip_rel_memory_address());
    }
    let mut s = String::new();
    if i.memory_base() != Register::None {
        write!(s, "R[{}]", gpr(i.memory_base())).unwrap();
    }
    if i.memory_index() != Register::None {
        write!(s, "{}R[{}]*{}", if s.is_empty() { "" } else { "+" }, gpr(i.memory_index()), i.memory_index_scale()).unwrap();
    }
    let d = i.memory_displacement64();
    // 32-bit addressing (prefix 67h: `movzbl -0x1(%edi),%eax`, ART's string compare): the sum wraps at 4 GiB, the
    // displacement a 32-bit number (iced gives it zero-extended), the registers' upper halves not part of it
    let a32 = i.memory_base().size() == 4 || i.memory_index().size() == 4;
    if a32 {
        if d != 0 || s.is_empty() {
            write!(s, "{}0x{:x}u", if s.is_empty() { "" } else { "+" }, d as u32).unwrap();
        }
        s = format!("(u64)(u32)({s})");
    } else if d != 0 || s.is_empty() {
        write!(s, "{}0x{:x}ull", if s.is_empty() { "" } else { "+" }, d).unwrap();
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
        _ if n > 0 => opsize(i, 0),
        OpKind::Immediate16 => 2,   // (an immediate alone: `out`, `push`, whose slot may be larger)
        OpKind::Immediate32 | OpKind::Immediate8to32 => 4,
        _ => 1,
    }
}
fn rd(i: &Instruction, n: u32) -> String {
    match i.op_kind(n) {
        OpKind::Register => rreg(i.op_register(n)),
        OpKind::Memory => format!("M{}{}({})", if ORDERED.with(|o| o.get()) { "A" } else { "" }, opsize(i, n) * 8, ea(i)),
        _ => {
            let [_, _, pi, pis] = PATCH.with(|p| p.get());
            if pi != 0 { let b = opsize(i, 0) * 8; format!("(u{b})({})", if i.code_size() == CodeSize::Code16 { dos16::patched(pi, pis, b) } else { patched_field(pi, pis, b) }) } else { format!("(u{})0x{:x}ull", opsize(i, 0) * 8, i.immediate(n)) }
        }
    }
}
fn wr(i: &Instruction, n: u32, v: &str) -> String {
    match i.op_kind(n) {
        OpKind::Register => wreg(i.op_register(n), v),
        _ if ORDERED.with(|o| o.get()) => format!("MR{}({},({}));", opsize(i, n) * 8, ea(i), v),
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
    // (cvtpi2ps from memory has no MMX register, but is the same conversion: FMOD Ex's SSE resamplers use it)
    if !(0..i.op_count()).any(is_mm) && !matches!(m, M::Emms | M::Femms | M::Cvtpi2ps) { return None; }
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
        // SSSE3's on MMX registers (libvpx's VP8 decoder). A sum across an operand takes both as one vector, as the packs do
        M::Pmaddubsw | M::Pmulhrsw | M::Psignb | M::Psignw | M::Psignd => named(&format!("{m:?}").to_lowercase()),
        M::Phaddw | M::Phaddd | M::Phaddsw | M::Phsubw | M::Phsubd | M::Phsubsw => pack(&format!("{m:?}").to_lowercase()),
        M::Pabsb => vop("pabs_b(s)"), M::Pabsw => vop("pabs_w(s)"), M::Pabsd => vop("pabs_d(s)"),
        // (three bits of an index count here, and bit 7, which makes a zero)
        M::Pshufb => format!("{{V m=vfrom64({}&0x8787878787878787ull);V r=pshufb(vfrom64(c->mm[{d}]),m);c->mm[{d}]=r.q[0];}}", src(1)),
        M::Palignr => format!("{{V r=palignr(vzero(),punpcklqdq(vfrom64({}),vfrom64(c->mm[{d}])),{});c->mm[{d}]=r.q[0];}}", src(1), i.immediate(2)),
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
            let (l, r) = if m == M::Cvtps2pi { ("sse_rintf(", ",c->mxcsr)") } else { ("", "") };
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
    /// An integer instruction of 8 to 64 bits on registers, memory and immediates, outside a DOS program's patched code
    fn lazy_ok(&self, i: &Instruction) -> bool {
        PATCH.with(|p| p.get()) == [0; 4] && i.op_count() >= 1
            && (0..i.op_count()).all(|n| match i.op_kind(n) { OpKind::Register => i.op_register(n).is_gpr(), OpKind::Memory => true, k => is_imm(k) })
            && matches!(opsize(i, 0), 1 | 2 | 4 | 8)
    }
    fn insn(&mut self, i: &Instruction, f: &Func, entries: &BTreeSet<u64>, entry: u64) -> String {
        NOT_A_REGISTER.with(|b| b.set(false));
        let ordered = marked_mov(i) || !self.img.ordered.is_empty() && self.img.ordered.contains(&i.ip());
        ORDERED.with(|o| o.set(ordered));
        let s = self.insn_emit(i, f, entries, entry);
        ORDERED.with(|o| o.set(false));
        if NOT_A_REGISTER.with(|b| b.get()) { return self.not_lifted(i); }
        if ordered { self.in_order(i, s) } else { s }
    }
    /// An ordered instruction's statement. A load written as MA and a store as MR are in order by themselves, and so is a
    /// locked instruction. Any other access (a vector's, a float's) is a plain one between two fences
    fn in_order(&mut self, i: &Instruction, s: String) -> String {
        if s.contains("LK_") || s.contains("X16_LOCK") { return s; }
        const PLAIN: [&str; 12] = ["M8(", "M16(", "M32(", "M64(", "MF32(", "MF64(", "MV(", "MW8(", "MW16(", "MW32(", "MW64(", "GP("];
        let word = |at: usize| at == 0 || !s.as_bytes()[at - 1].is_ascii_alphanumeric();
        if !PLAIN.iter().any(|m| s.match_indices(m).any(|(at, _)| word(at))) {
            self.in_order[0] += 1;
            return s;
        }
        self.in_order[1] += 1;
        // (after a jump or a call there is nothing to put a fence into)
        if i.flow_control() == iced_x86::FlowControl::Next { format!("ORDER();{s}ORDER();") } else { format!("ORDER();{s}") }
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
        if let Some(s) = extra(i, self.img.elf) {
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
            M::Mov => wr(i, 0, &rd(i, 1)),
            M::Movzx => wr(i, 0, &rd(i, 1)),
            M::Movsx | M::Movsxd => wr(i, 0, &format!("(s{})(s{}){}", bits, opsize(i, 1) * 8, rd(i, 1))),
            M::Lea => wr(i, 0, &ea(i)),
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
            M::Shl | M::Shr | M::Sar | M::Rol | M::Ror | M::Rcl | M::Rcr => {
                let op = format!("{m:?}").to_lowercase();
                let n = if i.op_count() == 1 { "1".to_string() } else { format!("(u8){}", rd(i, 1).replace(&format!("(u{bits})"), "")) };
                wr(i, 0, &format!("{op}{bits}(&f,{},{n})", rd(i, 0)))
            }
            // RFLAGS as a whole, as 32-bit code's pushfd and popfd (SDL2 toggles ID to see whether CPUID is there)
            M::Pushfq => "{u64 t=eflags_get(c,&f);PUSH64(t);}".into(),
            M::Popfq => "{u64 t=POP64();eflags_set(c,&f,(u32)t);}".into(),
            // (mingw's C library takes a sine and a cosine from the x87 in 64-bit code too: libvorbis makes its tables with them)
            M::Fsin => "ST(0)=sin(ST(0));c->fsw&=~0x400;".into(),
            M::Fcos => "ST(0)=cos(ST(0));c->fsw&=~0x400;".into(),
            M::Fsincos => "{double v=ST(0);ST(0)=sin(v);fpush(c,cos(v));c->fsw&=~0x400;}".into(),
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
            // (a far one goes through a selector, which no 64-bit Windows program does: data read as code)
            M::Call | M::Jmp if i.is_call_far_indirect() || i.is_jmp_far_indirect() => self.not_lifted(i),
            M::Call if i.op_kind(0) == OpKind::NearBranch64 && entries.contains(&i.near_branch_target()) => format!("PUSH64(0x{:x}ull);f_{:x}(c);", i.next_ip(), i.near_branch_target()),
            M::Call if i.op_kind(0) == OpKind::NearBranch64 => format!("PUSH64(0x{:x}ull);rt_call(c,0x{:x}ull);", i.next_ip(), i.near_branch_target()),
            // a call through an import slot the lifter bound to a function of another image lifted with this one: that
            // function, called by name while the slot still holds its address (the runtime wrote it at load); the
            // runtime's search of every lifted function by address, rt_dispatch, is left for a slot the app changed (LF6)
            M::Call if i.is_ip_rel_memory_operand() && self.bound.get(&i.ip_rel_memory_address()).is_some_and(|t| entries.contains(t)) => {
                let t = self.bound[&i.ip_rel_memory_address()];
                format!("{{u64 t={};PUSH64(0x{:x}ull);if(__builtin_expect(t==0x{t:x}ull,1))f_{t:x}(c);else rt_call(c,t);}}", rd(i, 0), i.next_ip())
            }
            M::Call => format!("{{u64 t={};PUSH64(0x{:x}ull);rt_call(c,t);}}", rd(i, 0), i.next_ip()),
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
                if i.is_ip_rel_memory_operand() {
                    if let Some(t) = self.bound.get(&i.ip_rel_memory_address()).filter(|t| entries.contains(t)) {
                        write!(s, "if(__builtin_expect(t==0x{t:x}ull,1)){{{}}}", tail_jump(*t, false, self.flags_in.contains(t))).unwrap();
                    }
                }
                s.push_str("rt_call(c,t);return;}");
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
    /// runtime's: c->fs_base, c->gs_base). Control, debug, MMX and mask registers are not lifted.
    fn foreign64(&mut self, i: &Instruction) -> Option<String> {
        use Mnemonic as M;
        let odd = |r: Register| !(r.is_gpr() || r.is_xmm() || r.is_ymm() || r.is_st());
        let regs: Vec<Register> = (0..i.op_count()).filter(|&n| i.op_kind(n) == OpKind::Register).map(|n| i.op_register(n)).filter(|r| odd(*r)).collect();
        if regs.is_empty() {
            return None;
        }
        if !regs.iter().all(|r| r.is_segment_register()) {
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
            if let Some(s) = if i.code_size() == CodeSize::Code16 { dos16::insn(i) } else { dos::insn(i) } {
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
        // a selector stored (a C runtime's crash report writes all six): the ones 32-bit Windows gives a program
        if m == M::Mov && i.op_count() == 2 && i.op_kind(1) == OpKind::Register && i.op_register(1).is_segment_register() {
            let sel = match i.op_register(1) { Register::CS => 0x1B, Register::FS => 0x3B, Register::GS => 0, _ => 0x23 };
            return Some(wr(i, 0, &format!("0x{sel:x}u")));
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
                let [_, _, pi, pis] = PATCH.with(|p| p.get());
                let v = if !is_imm(i.op_kind(0)) { rd(i, 0) } else if pi != 0 { patched_field(pi, pis, slot * 8) } else { format!("(u{})0x{:x}ull", slot * 8, i.immediate(0)) };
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
            // a call through an import slot bound to a function of another image lifted with this one (LF6), as in 64-bit code
            M::Call if import_slot(i).and_then(|a| self.bound.get(&a)).is_some_and(|t| entries.contains(t)) => {
                let t = self.bound[&import_slot(i).unwrap()];
                format!("{{u32 t={};PUSH32(0x{next:x}u);if(__builtin_expect(t==0x{t:x}u,1))f_{t:x}(c);else rt_call(c,t);}}", rd(i, 0))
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
                    // (an import thunk to a function of another image lifted with this one: LF6, as a call's)
                    if let Some(t) = import_slot(i).and_then(|a| self.bound.get(&a)).filter(|t| entries.contains(t)) {
                        write!(s, "if(__builtin_expect(t==0x{t:x}u,1)){{{}}}", goto(*t)).unwrap();
                    }
                }
                s.push_str("rt_call(c,t);return;}");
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
            // PUSHA / POPA with the operand-size prefix (66 60, 66 61): the low 16 bits of each, and POPA writes only
            // those (Prey's CPUID check saves the registers so around CPUID)
            M::Pusha => "{u16 sp=(u16)R[RSP];PUSH16((u16)R[0]);PUSH16((u16)R[1]);PUSH16((u16)R[2]);PUSH16((u16)R[3]);PUSH16(sp);PUSH16((u16)R[5]);PUSH16((u16)R[6]);PUSH16((u16)R[7]);}".into(),
            M::Popa => "{u16 v;v=POP16();R[7]=(R[7]&~0xFFFFull)|v;v=POP16();R[6]=(R[6]&~0xFFFFull)|v;v=POP16();R[5]=(R[5]&~0xFFFFull)|v;R[RSP]=(u32)(R[RSP]+2);v=POP16();R[3]=(R[3]&~0xFFFFull)|v;v=POP16();R[2]=(R[2]&~0xFFFFull)|v;v=POP16();R[1]=(R[1]&~0xFFFFull)|v;v=POP16();R[0]=(R[0]&~0xFFFFull)|v;}".into(),
            // EFLAGS: the arithmetic flags and DF from the function's flags, AC, ID and NT (CPU detection toggles them) from the CPU
            // (a DOS program's interrupt flag is the runtime's: `pushfd; cli; ...; popfd` puts back what it was)
            M::Pushfd if self.img.dos => "{u32 t=(eflags_get(c,&f)&~0x200u)|(dos_if?0x200u:0);PUSH32(t);}".into(),
            M::Popfd if self.img.dos => "{u32 t=POP32();eflags_set(c,&f,t);DOS_POPF_IF(t);}".into(),
            M::Pushfd => "{u32 t=eflags_get(c,&f);PUSH32(t);}".into(),
            M::Popfd => "{u32 t=POP32();eflags_set(c,&f,t);}".into(),
            // their 16-bit forms: the low half, which has all the function's flags and NT; popf leaves AC and ID as they were
            M::Pushf if self.img.dos => "{u32 t=(eflags_get(c,&f)&~0x200u)|(dos_if?0x200u:0);PUSH16(t);}".into(),
            M::Popf if self.img.dos => "{u32 t=POP16();eflags_set(c,&f,t|(c->eflags&0xFFFF0000u));DOS_POPF_IF(t);}".into(),
            M::Pushf => "{u32 t=eflags_get(c,&f);PUSH16(t);}".into(),
            M::Popf => "{u32 t=POP16();eflags_set(c,&f,t|(c->eflags&0xFFFF0000u));}".into(),
            // ---- loops on ECX, or with the prefix 67h on CX ----
            M::Loop | M::Loope | M::Loopne | M::Jecxz | M::Jcxz => {
                let cx = m == M::Jcxz || m != M::Jecxz && !format!("{:?}", i.code()).ends_with("_ECX");
                let (count, dec) = if cx { ("(u16)R[RCX]", "R[RCX]=(R[RCX]&~0xFFFFull)|(u16)(R[RCX]-1)") } else { ("(u32)R[RCX]", "R[RCX]=(u32)(R[RCX]-1)") };
                let t = goto(i.near_branch_target());
                match m {
                    M::Jecxz | M::Jcxz => format!("if(!{count}){{{t}}}"),
                    M::Loop => format!("{dec};if({count}){{{t}}}"),
                    M::Loope => format!("{dec};if({count}&&f.zf){{{t}}}"),
                    _ => format!("{dec};if({count}&&!f.zf){{{t}}}"),
                }
            }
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
                        format!("{{{n}u{bits} o=LK_FETCH({op},ATOM{bits}({addr}),{arg});f.cf=(o>>n)&1;}}")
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
        let mut s = if !f.alts.is_empty() && f.pads.is_empty() {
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
            // (PROF_FN and RESUME_FLAGS do nothing, rt/cpu.h: PROF_FN is where backend.rs's local_regs_fn finds the body)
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
            // (32-bit code: the soft entries inside it, a catch block the C++ runtime calls among them, are more
            // ways into the body; each call has a landing of its own, since what it calls may resume in it)
            for a in &f.alts {
                writeln!(w, "void f_{a:x}(Cpu*__restrict c){{LANDING_AT(b_{entry:x},0x{a:x}ull);}}").unwrap();
            }
            write!(w, "static void b_{entry:x}(Cpu*__restrict c,u64 resume){{Flags f={{0}};(void)f;if(resume){{switch(resume){{").unwrap();
            for p in f.pads.union(&f.alts) {
                if f.insns.contains_key(p) && f.leaders.contains(p) { // (a pad lifted as an entry of its own goes to the default)
                    write!(w, "case 0x{p:x}ull:goto L_{p:x};").unwrap();
                }
            }
            // (32-bit code: a pad's address is a stub that looks for the frame to resume in, so one that is not
            // this function's would look again: rt_land_miss stops)
            w.push_str(if self.img.bits == 32 { "default:rt_land_miss(c,resume);}}\n" } else { "default:rt_call(c,resume);return;}}\n" });
            write!(w, "goto L_{entry:x};\n").unwrap();
            w
        };
        if self.img.dos {
            // a DOS program's function starts with its caller's flags (`call __doserror` right after `int 21h`
            // reads CF): see the calls and returns below
            let first = s.find("Flags f={0};").expect("a function's flags");
            s.replace_range(first..first + "Flags f={0};".len(), "Flags f;eflags_set(c,&f,c->eflags);");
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
        let again_ok = f.pads.is_empty() && f.alts.is_empty() && !self.img.dos && again_span() != 0
            && self.rare.as_ref().map_or(true, |r| r.contains(&entry));
        let mut again: BTreeMap<u64, BTreeSet<u64>> = BTreeMap::new();
        let mut ticks: BTreeSet<u64> = BTreeSet::new();
        if again_ok {
            for (e, body) in count_loops(f, entry, entries, self.cut, self.img.elf) {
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
        let polls = poll_loops(f, entry);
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
                if polls.contains(&ip) { writeln!(s, "REREAD();").unwrap(); }
            }
            if again.contains_key(&ip) { self.lazy = None; writeln!(s, "A_{ip:x}:;").unwrap(); }
            // code the program writes over (an immediate, a displacement: dos.rs, written_fields): those fields from memory;
            // another byte of a DOS program's: each instruction the program makes of this one, by the byte it wrote (dos::variants)
            let mut patch = [0u64; 4];
            let mut linked: Vec<u8> = Vec::new();   // the instruction's bytes, when the program writes one of them
            if self.img.patched.range(ip..i.next_ip()).next().is_some() {
                if let Some((a, d, _)) = self.img.sections.iter().find(|(a, d, _)| ip >= *a && ip < *a + d.len() as u64) {
                    let bytes = &d[(ip - a) as usize..];
                    let mut dec = iced_x86::Decoder::with_ip(32, bytes, ip, iced_x86::DecoderOptions::NONE);
                    let ins = dec.decode();
                    let co = dec.get_constant_offsets(&ins);
                    let hit = |o: usize, n: usize| n > 0 && self.img.patched.range(ip + o as u64..ip + (o + n) as u64).next().is_some();
                    if co.has_displacement() && hit(co.displacement_offset(), co.displacement_size()) { patch[0] = ip + co.displacement_offset() as u64; patch[1] = co.displacement_size() as u64; }
                    if co.has_immediate() && hit(co.immediate_offset(), co.immediate_size()) { patch[2] = ip + co.immediate_offset() as u64; patch[3] = co.immediate_size() as u64; }
                    if self.img.dos { linked = bytes[..i.len()].to_vec(); }
                    else if patch == [0; 4] { eprintln!("self-modifying code: the code at 0x{ip:x} ({i}) is written over, not in a displacement or an immediate"); }
                }
            }
            PATCH.with(|p| p.set(patch));
            PATCH_READ.with(|p| p.borrow_mut().clear());
            let mut body = self.insn(i, f, entries, entry);
            let read = PATCH_READ.with(|p| std::mem::take(&mut *p.borrow_mut()));   // the fields it has from memory
            let mut guard = String::new();   // what stops the app where the program wrote what was not lifted
            if !linked.is_empty() {
                // the written bytes the C does not read: all but the fields it has from memory (a jump's distance is a
                // field it does not read)
                let read = [(read.contains(&patch[0]), patch[0], patch[1]), (read.contains(&patch[2]), patch[2], patch[3])];
                let at: Vec<usize> = (0..linked.len()).filter(|&k| { let a = ip + k as u64; self.img.patched.contains(&a) && !read.iter().any(|&(r, b, n)| r && a >= b && a < b + n) }).collect();
                let when = |w: &[(u64, u8)]| w.iter().map(|&(a, v)| format!("{}==0x{v:x}", patched_byte(a))).collect::<Vec<_>>().join("&&");
                if !at.is_empty() {
                    let was = when(&at.iter().map(|&k| (ip + k as u64, linked[k])).collect::<Vec<_>>());
                    let others = dos::variants(i, &linked, &at).into_iter().filter_map(|(w, j)| {
                        PATCH_READ.with(|p| p.borrow_mut().clear());
                        let b = self.insn(&j, f, entries, entry);
                        let reads = PATCH_READ.with(|p| std::mem::take(&mut *p.borrow_mut()));
                        read.iter().all(|&(r, a, _)| !r || reads.contains(&a)).then_some((w, b))
                    }).collect::<Vec<_>>();
                    if others.is_empty() {
                        eprintln!("dos: the code at 0x{ip:x} ({i}) is written over, not in a field its translation reads: it runs as it was linked, and stops the app when it is not");
                        guard = format!("if(!({was}))rt_trap(0x{ip:x});");
                    } else {
                        let mut s = format!("if({was}){{{body}}}");
                        for (w, b) in &others { write!(s, "else if({}){{{b}}}", when(w)).unwrap(); }
                        body = format!("{s}else rt_trap(0x{ip:x});");
                    }
                }
            } else if patch != [0; 4] {   // (an instruction whose form does not ask for its field: a branch, an MMX shift)
                for a in [patch[0], patch[2]] { if a != 0 && !read.contains(&a) { eprintln!("self-modifying code: the field at 0x{a:x} is written over, and the code at 0x{ip:x} ({i}) keeps the one it was lifted with"); } }
            }
            PATCH.with(|p| p.set([0; 4]));
            if self.img.dos {
                body.push_str(&dos::stack_load(f.insns.range(..ip).next_back().map(|(_, p)| p), i, f.insns.range(ip + 1..).next().map(|(_, n)| n)));
            }
            if i.rflags_modified() != 0 && self.lazy.is_none_or(|l| l.ip != ip) { self.lazy = None; }
            // a DOS program's divide error goes to its exception handler (Daggerfall's skips the instruction with EAX
            // and EDX 0: its faction simulation divides by zero)
            if self.img.dos && matches!(i.mnemonic(), Mnemonic::Div | Mnemonic::Idiv) {
                let trap = format!("rt_trap(0x{:x});", i.ip());
                if let Some(k) = body.find(&trap) {
                    body.replace_range(k..k + trap.len(), &format!("{{dos_divide_error(c,0x{:x}u,0x{:x}u);}}else{{", i.ip(), i.next_ip()));
                    body.insert(body.len() - 1, '}');
                }
            }
            if !guard.is_empty() { body.insert_str(0, &guard); }
            // (a return the program may have written over this instruction: dos.rs)
            if self.img.dos && self.img.patched.contains(&(ip | 1 << 63)) {
                body = format!("if(M8((u32)(0x{ip:x} + copy_))==0xC3){{u32 t_=M32(R[RSP]);R[RSP]=(u32)(R[RSP]+4);c->eflags=eflags_get(c,&f);dos_ret(c,t_);return;}}{body}");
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
        if self.img.dos && s[head_len..].contains(" + copy_)") {
            // code the program writes over, read where it runs: how far the copy of this function that runs is from it
            // (rt/cpu.h dos_copy; 0 for the original, and for what a copy calls or an interrupt runs meanwhile)
            let first = if s[..head_len].contains(",u64 at){Flags") { format!("at?(u32)at:0x{entry:x}u") } else if s[..head_len].contains(",u64 resume){Flags") { format!("resume?(u32)resume:0x{entry:x}u") } else { format!("0x{entry:x}u") };
            let at = s[..head_len].find("(void)f;").expect("a function's flags") + "(void)f;".len();
            s.insert_str(at, &format!("const u32 copy_=dos_copy({first});"));
        }
        // a body too large for clang to compile in reasonable time: in parts (split_body)
        let plain = f.alts.is_empty();
        if f.pads.is_empty() && !self.img.elf && !self.img.dos && std::env::var_os("LIFTER_MUSTTAIL").is_none() && s.len() - head_len > part_bytes() {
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
        // (Not with a loop that counts its rounds, AGAIN: re-entered through its switch, its body would read rl unset.)
        if local_regs() != 0 && again.is_empty() && self.img.elf && f.pads.is_empty() && f.alts.is_empty() && !self.img.dos && s[..head_len].contains("PROF_FN(")
            && (local_regs() == 2 || has_loop(&s, head_len)) {
            let mut t = local_regs_fn(&s, head_len);
            t.push_str("}\n#undef R\n#define R (c->r)\n");
            return t;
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

/// The most instructions of a loop that takes REREAD though its rounds may differ (poll_loops).
const POLL_MAX: usize = 16;

/// The loops that wait for another thread by reading memory (rt/cpu.h REREAD), by the instruction each starts at: a
/// loop (what its start leads to up to the jump back) that reads memory at the same addresses each round (no register
/// an address is made of is written in it) and writes none, with no call (Rise of the Tomb Raider's
/// `L: mov rax,[rcx]; cmp rax,rsi; je L`, waiting while another thread fills a table). In C such a loop reads memory
/// nothing in it writes, and the compiler may read it once, before the loop: this one became `loop br 0`, a wait for
/// ever. Two kinds:
/// - No register and no flag goes from one round into the next: every round does the same, so only a change of the
///   memory ends the loop, and it is a wait. It takes REREAD at any length.
/// - Something does (a count of the rounds). It may still be a wait, or arithmetic that reads its constants. Up to
///   POLL_MAX instructions it takes REREAD; a longer one is left as it is.
/// LIFTER_DEBUG=1 names each, the ones left too.
fn poll_loops(f: &Func, entry: u64) -> BTreeSet<u64> {
    let mut out = BTreeSet::new();
    let mut info = InstructionInfoFactory::new();
    let dbg = std::env::var_os("LIFTER_DEBUG").is_some();
    for (&ip, i) in &f.insns {
        if !matches!(i.flow_control(), FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch) || !is_near(i) { continue; }
        let t = i.near_branch_target();
        if t > ip || !f.insns.contains_key(&t) || (!dbg && out.contains(&t)) { continue; }
        // what each instruction finds already written in this round, on every path from the start (registers by name,
        // flags by bit): the loop is the instructions this reaches. Given up at the first that rules the loop out
        let mut at: BTreeMap<u64, (BTreeSet<Register>, u32)> = BTreeMap::from([(t, (BTreeSet::new(), 0))]);
        let mut work = vec![t];
        let (mut reads, mut other, mut closed) = (false, false, false);
        let (mut addressed, mut written) = (BTreeSet::new(), BTreeSet::new());
        while let (Some(p), false) = (work.pop(), other) {
            let j = &f.insns[&p];
            let fc = j.flow_control();
            let jump = matches!(fc, FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch);
            // (a call, a return, a jump through a pointer: the loop is more than these instructions)
            if j.has_lock_prefix() || !(fc == FlowControl::Next || jump && is_near(j)) { other = true; break; }
            let ji = info.info(j);
            for m in ji.used_memory() {
                match m.access() {
                    OpAccess::Read | OpAccess::CondRead => reads = true,
                    OpAccess::NoMemAccess => {}
                    _ => other = true,
                }
                for r in [m.base(), m.index()] { if r != Register::None && r != Register::RIP && r != Register::EIP { addressed.insert(r.full_register()); } }
            }
            let (mut regs, mut flags) = at[&p].clone();
            for u in ji.used_registers() {
                if matches!(u.access(), OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite) { written.insert(u.register().full_register()); }
                if u.access() == OpAccess::Write { regs.insert(u.register()); }
            }
            flags |= j.rflags_modified();
            let mut next = Vec::new();
            if fc != FlowControl::UnconditionalBranch { next.push(j.next_ip()); }
            if jump { next.push(j.near_branch_target()); }
            for n in next {
                if n == t { closed |= p == ip; continue; }
                if n < t || n > ip || !f.insns.contains_key(&n) { continue; }   // (a way out)
                match at.get_mut(&n) {
                    None => { at.insert(n, (regs.clone(), flags)); work.push(n); }
                    Some((r, fl)) => {
                        let (k, l) = (r.len(), *fl);
                        r.retain(|x| regs.contains(x)); *fl &= flags;
                        if r.len() != k || *fl != l { work.push(n); }
                    }
                }
            }
        }
        // (the same addresses each round: a loop that walks memory, a string's bytes or a list, reads new ones)
        if !closed || !reads || other || !addressed.is_disjoint(&written) { continue; }
        // a register the loop writes, read where this round may not have written it yet: the round before's
        let carried = at.iter().any(|(p, (regs, flags))| {
            let j = &f.insns[p];
            j.rflags_read() & !flags != 0 || info.info(j).used_registers().iter().any(|u| {
                let (r, full) = (u.register(), u.register().full_register());
                !matches!(u.access(), OpAccess::Write | OpAccess::None | OpAccess::NoMemAccess) && written.contains(&full)
                    && !regs.iter().any(|w| *w == r || w.full_register() == full && w.size() >= 4 && w.size() >= r.size())
            })
        });
        let n = at.len();
        let takes = !carried || n <= POLL_MAX;
        if dbg { eprintln!("a loop that only reads memory: 0x{t:x} to 0x{ip:x} in the function 0x{entry:x}, {n} instructions, {}{}", if carried { "a register goes round" } else { "each round the same" }, if takes { "" } else { ", left as it is" }); }
        if takes { out.insert(t); }
    }
    out
}

/// The functions whose loops count their rounds (rt/cpu.h AGAIN): the ones nothing shows are called often. A
/// function called often is compiled well by the engine after some calls, and the count would only cost it: each
/// loop that counts adds an entry to the function, which is code (Stockfish: 30% more with every function's
/// outermost loops counting) and keeps less of the function's state known across the loop.
/// Called often: called from inside a loop, or by itself, or by a function that is called often. The rest are the
/// program's entry, a thread's start, what those call once, and the functions only reached through a pointer.
fn rare_funcs(funcs: &BTreeMap<u64, Func>, cut: &BTreeSet<u64>) -> BTreeSet<u64> {
    let mut calls: BTreeMap<u64, Vec<u64>> = BTreeMap::new();
    let mut often: BTreeSet<u64> = BTreeSet::new();
    let entries: BTreeSet<u64> = funcs.keys().copied().collect();
    for (&e, f) in funcs {
        let fl = Flow::new(f, e, &entries, cut);
        let mut looped = vec![false; fl.at.len()];
        for body in fl.loops(&vec![true; fl.at.len()]) {
            for k in body { looped[k as usize] = true; }
        }
        for (k, i) in f.insns.values().enumerate() {
            if !matches!(i.flow_control(), FlowControl::Call | FlowControl::UnconditionalBranch | FlowControl::ConditionalBranch) || !is_near(i) { continue; }
            let t = i.near_branch_target();
            // (a jump to another function is a call of it; a jump to this one's entry is a loop)
            if funcs.contains_key(&t) && (i.flow_control() == FlowControl::Call || (t != e && (!f.insns.contains_key(&t) || cut.contains(&t)))) {
                if t == e || looped[k] { often.insert(t); }
                calls.entry(e).or_default().push(t);
            }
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
    /// the landing pads of the exception tables (eh32.rs): no functions, places a function goes on at
    pads: BTreeSet<u64>,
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
            if img.is_code(t) && !slots.contains(&(va + 4 * k as u64)) && img.pointer_at(va + 4 * k as u64, t) {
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
    // what the exception tables name (eh32.rs): the funclets are entries whatever their first bytes look like
    let eh = eh32::eh32(img);
    let forced = &forced.union(&eh.funclets).copied().collect::<BTreeSet<u64>>();
    cand.extend(forced.iter().copied());
    cand.extend(eh.pads.iter().copied());
    let mut soft: BTreeSet<u64> = BTreeSet::new();
    let mut rejected: BTreeMap<u64, bool> = BTreeMap::new(); // -> it is inside an instruction
    // (a DOS program's fixups to the fields it writes in its own code: dos.rs)
    if img.dos { rejected.extend(dos::FIELDS.lock().unwrap().iter().map(|&a| (a, false))); }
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
            let mut later: BTreeMap<u64, (_, _)> = BTreeMap::new();   // (dos::DOUBTED: calls and references of theirs)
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
                if img.dos && dos::DOUBTED.lock().unwrap().contains(&s) { later.insert(s, (calls, refs)); funcs.insert(s, f); continue; }
                hard.extend(calls.into_iter().filter(|&t| img.is_code(t) && known.get(t) != 2));
                cand.extend(refs);
                funcs.insert(s, f);
            }
            soft.retain(|s| !hard.contains(s));
            // two soft functions that read the same bytes as different instructions: the one whose entry is inside
            // an instruction of the other is a number that looked like an address (unless that other one is doubted too)
            let inside_of = |skip: &BTreeSet<u64>| -> BTreeSet<u64> {
                let mut inner = Cover::new(img);
                let of: Vec<&Func> = funcs.iter().filter(|(e, _)| soft.contains(e) && !skip.contains(e)).map(|(_, f)| f).collect();
                // the tables first, the hard functions' too: what one read past a call that does not return may be the
                // table of another (a landing pad that ends in _Unwind_Resume, before the table of its function's switch)
                for &(a, e) in of.iter().flat_map(|f| &f.data) {
                    (a..e).for_each(|x| inner.set(x, 3));
                }
                // (a hard one's only where nothing known is code: a table whose bound was lost is read too long)
                for &(a, e) in funcs.iter().filter(|(e, _)| hard.contains(e)).flat_map(|(_, f)| &f.data) {
                    (a..e).filter(|&x| known.get(x) == 3).for_each(|x| inner.set(x, 3));
                }
                for f in &of {
                    for (&ip, i) in &f.insns {
                        if inner.get(ip) == 3 { continue; }
                        for a in ip + 1..i.next_ip() {
                            if inner.get(a) != 3 { inner.set(a, 2); }
                        }
                    }
                }
                soft.iter().copied().filter(|s| inner.get(*s) >= 2 && !forced.contains(s)).collect()
            };
            let doubted = inside_of(&BTreeSet::new());
            for s in inside_of(&doubted) {
                rejected.insert(s, true);
                soft.remove(&s);
                funcs.remove(&s);
            }
            if (hard.len(), soft.len(), cand.len(), rejected.len()) != before {
                continue;
            }
            // (all the others are settled, so a doubtful entry that is still one is accepted: an entry its calls make
            // is never taken back)
            for (s, (calls, refs)) in later {
                if !soft.contains(&s) { continue; }
                hard.extend(calls.into_iter().filter(|&t| img.is_code(t) && known.get(t) != 2));
                cand.extend(refs);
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
    let first = open_found(img, &hard, &mut soft, &mut funcs, &rejected);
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
        // every instruction and table by its address, with the function it is of
        let mut held: Vec<(u64, u64, u64)> = funcs.iter().flat_map(|(&e, f)| f.insns.values().map(move |i| (i.ip(), i.next_ip(), e)).chain(f.data.iter().map(move |&(a, b)| (a, b, e)))).collect();
        held.sort_unstable();
        let holder = |a: u64| held[..held.partition_point(|h| h.0 <= a)].iter().rev().take(64).find(|h| h.0 < a && a < h.1).copied();
        for (s, inside) in &rejected {
            let by = if *inside { holder(*s).map(|(ip, _, e)| format!(" (of 0x{e:x}'s instruction at 0x{ip:x}{})", if hard.contains(&e) { ", a hard entry" } else { "" })).unwrap_or_default() } else { String::new() };
            // why it was turned down: in a table, another function's instruction in its way, code that runs into
            // no code, a first line no compiler writes
            let why = if *inside { String::new() } else if known.get(*s) == 3 { format!(" (in a table{})", holder(s + 1).map(|(_, _, e)| format!(" of 0x{e:x}")).unwrap_or_default()) } else {
                let (f, _, _) = decode_func(img, *s, &hard);
                let clash = f.insns.keys().copied().find(|&a| known.get(a) == 2);
                if let Some(a) = clash { format!(" (0x{a:x} is inside an instruction{})", holder(a).map(|(_, _, e)| format!(" of 0x{e:x}")).unwrap_or_default()) }
                else if f.bad { format!(" (runs into bytes that are no code; its last instruction ends at 0x{:x})", f.insns.last_key_value().map(|(_, i)| i.next_ip()).unwrap_or(*s)) }
                else if !starts_as_code(&f, *s) { " (starts as no compiled function does)".into() } else { String::new() }
            };
            eprintln!("no entry 0x{s:x}: {}{by}{why}", if *inside { "inside an instruction" } else { "does not decode as code" });
        }
    }
    // a landing pad is no function: the functions whose code holds it go on there after an exception (the function
    // that names the table took it into its body, decode_func; so does any other body its code is part of), and
    // its address in the table of functions is a stub that finds the frame to go on in (rt_land32)
    let pads: BTreeSet<u64> = eh.pads.iter().copied().filter(|p| !hard.contains(p)).collect();
    for p in &pads { funcs.remove(p); soft.insert(*p); }
    for f in funcs.values_mut() {
        let (Some((&lo, _)), Some((&hi, _))) = (f.insns.first_key_value(), f.insns.last_key_value()) else { continue };
        for &p in pads.range(lo..=hi) {
            if f.insns.contains_key(&p) { f.pads.insert(p); f.leaders.insert(p); }
        }
    }
    // a soft entry inside another function's code is one more way into that function's body, not a copy of its
    // code: first the hard functions, then the soft ones, the largest first (one that holds another comes before it)
    let mut owner: std::collections::HashMap<u64, u64> = std::collections::HashMap::new();
    // (by the code they had before open_found: a function that had a body of its own keeps it. Those it added come last)
    let held = |funcs: &BTreeMap<u64, Func>, e: u64| -> Vec<u64> { first.get(&e).cloned().unwrap_or_else(|| funcs[&e].insns.keys().copied().collect()) };
    for &e in funcs.keys().filter(|e| hard.contains(e)) {
        for a in held(&funcs, e) {
            owner.entry(a).or_insert(e);
        }
    }
    let mut order: Vec<u64> = soft.iter().copied().filter(|s| !pads.contains(s)).collect();
    order.sort_by_key(|s| (first.get(s).is_some_and(Vec::is_empty), std::cmp::Reverse(held(&funcs, *s).len()), *s));
    for s in order {
        match owner.get(&s).copied() {
            Some(body) => {
                funcs.remove(&s);
                let f = funcs.get_mut(&body).unwrap();
                f.alts.insert(s);
                f.leaders.insert(s);
            }
            None => {
                for a in held(&funcs, s) {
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
        pads,
    }
}

/// Once the functions of a 32-bit app are all found: the jumps still open in them (open_func). It takes nothing from what
/// was found: every function stays, with its entry and all it had, no address is turned down, and no entry cuts another
/// function (what the new code calls is a soft entry). Where the new code does not fit the code already known (an
/// instruction of the one starts inside an instruction or a table of the other), or calls what is no function, the
/// function is left as it was and its jumps stay open. Returned: the addresses a changed function's instructions had
/// before; none for a function it added.
fn open_found(img: &Image, hard: &BTreeSet<u64>, soft: &mut BTreeSet<u64>, funcs: &mut BTreeMap<u64, Func>, rejected: &BTreeMap<u64, bool>) -> BTreeMap<u64, Vec<u64>> {
    let mut first: BTreeMap<u64, Vec<u64>> = BTreeMap::new();
    let mut queue: Vec<u64> = funcs.iter().filter(|(_, f)| has_open_jump(f)).map(|(&e, _)| e).collect();
    if img.dos || queue.is_empty() { return first; }
    let debug = std::env::var_os("LIFTER_DEBUG").is_some();
    let mut known = Cover::new(img);
    for f in funcs.values() { known.add(f); }
    let fits = |known: &Cover, i: &Instruction| known.get(i.ip()) < 2 && (i.ip() + 1..i.next_ip()).all(|a| known.get(a) != 1);
    // the function at `t` and those it calls in turn that are not known yet; None when one of them is none
    let reach = |known: &Cover, funcs: &BTreeMap<u64, Func>, t: u64, refs: &mut BTreeSet<u64>| -> Option<BTreeMap<u64, Func>> {
        let (mut new, mut work): (BTreeMap<u64, Func>, Vec<u64>) = (BTreeMap::new(), vec![t]);
        while let Some(t) = work.pop() {
            if funcs.contains_key(&t) || new.contains_key(&t) { continue; }
            let (f, calls, r) = decode_func(img, t, hard);
            if !f.insns.contains_key(&t) || f.bad || !f.insns.values().all(|i| fits(known, i)) { return None; }
            work.extend(calls.into_iter().filter(|&c| img.is_code(c)));
            refs.extend(r);
            new.insert(t, f);
        }
        Some(new)
    };
    while let Some(e) = queue.pop() {
        let Some((f, calls, mut refs)) = open_func(img, e, hard) else { continue };
        let old = &funcs[&e];
        let put_back = |why: &str| if debug { eprintln!("open tables of 0x{e:x} put back: {why}"); };
        if !old.insns.keys().all(|a| f.insns.contains_key(a)) || !old.tables.iter().all(|(ip, ts)| f.tables.get(ip) == Some(ts)) { put_back("not the function it was"); continue; }
        if let Some((a, _)) = f.insns.iter().find(|(a, i)| !old.insns.contains_key(a) && !fits(&known, i)) { put_back(&format!("0x{a:x} is inside other code")); continue; }
        let mut new: BTreeMap<u64, Func> = BTreeMap::new();
        let mut wrong = None;
        for t in calls.into_iter().filter(|&t| img.is_code(t) && !funcs.contains_key(&t)) {
            match reach(&known, funcs, t, &mut refs) { Some(n) => new.extend(n), None => { wrong = Some(t); break; } }
        }
        if let Some(t) = wrong { put_back(&format!("it calls 0x{t:x}, which is no function")); continue; }
        // an address the new code holds: a function when it looks like one, as in discover32, and else a number
        let mut seen: BTreeSet<u64> = BTreeSet::new();
        while let Some(t) = refs.pop_first() {
            if !seen.insert(t) || !img.is_code(t) || funcs.contains_key(&t) || new.contains_key(&t) || rejected.contains_key(&t) { continue; }
            let mut more = BTreeSet::new();
            let Some(n) = reach(&known, funcs, t, &mut more) else { continue };
            if known.get(t) != 1 && !starts_as_code(&n[&t], t) { continue; }
            new.extend(n);
            refs.extend(more);
        }
        first.entry(e).or_insert_with(|| old.insns.keys().copied().collect());
        for (t, n) in new {
            if has_open_jump(&n) { queue.push(t); }
            for i in n.insns.values() { known.set(i.ip(), 1); (i.ip() + 1..i.next_ip()).for_each(|a| known.set(a, 2)); }
            first.insert(t, Vec::new());
            soft.insert(t);
            funcs.insert(t, n);
        }
        for i in f.insns.values().filter(|i| !funcs[&e].insns.contains_key(&i.ip())) { known.set(i.ip(), 1); (i.ip() + 1..i.next_ip()).for_each(|a| known.set(a, 2)); }
        funcs.insert(e, f);
    }
    first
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
/// An arithmetic instruction or a `mov` that writes through CS, which Windows never lets a program do: the UTF-16 text
/// "./" is `add cs:[edi],ch`.
fn writes_code(i: &Instruction) -> bool {
    use Mnemonic as M;
    i.code_size() == iced_x86::CodeSize::Code32 && i.segment_prefix() == Register::CS && i.op_kind(0) == OpKind::Memory
        && matches!(i.mnemonic(), M::Add | M::Or | M::Adc | M::Sbb | M::And | M::Sub | M::Xor | M::Mov | M::Inc | M::Dec)
        && !DOS.with(|d| d.get())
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
    let mut called = false;   // behind a call that may not return: perhaps a text
    for _ in 0..24 {
        let Some(i) = f.insns.get(&ip) else { break };
        if !called && writes_code(i) { return false; }
        called |= matches!(i.flow_control(), FlowControl::Call | FlowControl::IndirectCall);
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

/// The declarations of the lifted functions a file's code names (`f_<address>`), in the order of their addresses
fn declarations(code: &str, table: &BTreeSet<u64>) -> String {
    let b = code.as_bytes();
    let mut named = BTreeSet::new();
    for (i, _) in code.match_indices("f_") {
        if i > 0 && (b[i - 1].is_ascii_alphanumeric() || b[i - 1] == b'_') { continue; }
        let hex = &code[i + 2..][..b[i + 2..].iter().take_while(|c| c.is_ascii_hexdigit()).count()];
        if let Some(e) = u64::from_str_radix(hex, 16).ok().filter(|e| table.contains(e)) { named.insert(e); }
    }
    named.iter().map(|e| format!("void f_{e:x}(Cpu*c);\n")).collect()
}

/// The API set Windows' own DLLs take the C runtime from: C++'s exceptions and type information (vcruntime140.dll's, where
/// the app has it lifted), and ucrtbase's functions under names that begin with _o_ (rt/process.c, find_import)
fn crt_private(dll: &str) -> bool { dll.to_ascii_lowercase().starts_with("api-ms-win-crt-private-") }
#[cfg(not(target_family = "wasm"))]
fn main() {
    // (the backwards walk to a jump table's bound is recursive: give it room whatever the function's length)
    let done = std::thread::Builder::new().stack_size(256 << 20).spawn(lift).expect("thread").join();
    if done.is_err() {
        std::process::exit(101);
    }
}
// Built for WebAssembly (wasm32-wasip1: the page's lifter, docs/building-in-the-page.md) there are no threads: the
// main stack is made as large instead, by the link (build.rs)
#[cfg(target_family = "wasm")]
fn main() { lift() }

fn lift() {
    let args: Vec<String> = std::env::args().collect();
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
        eprintln!("usage: lifter <image.exe> <out.c> [--split N] [--base hex] [--entry hex]... [--builtin name.dll]... [--dll-dir <folder>=<guest folder>]... [--load <file>=<name>]... [--trace-pc] [--platform atari-2600|atari-800xl]");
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
    // a 16-bit MZ program: real-mode DOS (dos16.rs), on the DOS runtime
    if std::fs::read(exe).map(|d| dos16::is_mz16(&d)).unwrap_or(false) {
        if let Err(e) = dos16::lift(exe, &args[2], &args) { eprintln!("lifter: {e}"); std::process::exit(1); }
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
    let mut pending_loads = loads.clone(); pending_loads.reverse();
    loop {
        let Some((name, path)) = queue.pop().or_else(|| { if eager == 0 { eager = mods.len(); } pending_loads.pop() }) else { break };
        let base_name = name.rsplit('/').next().unwrap_or(&name).to_string();
        if mods.iter().any(|(n, _)| n.rsplit('/').next().unwrap_or(n).eq_ignore_ascii_case(&base_name)) { continue; }
        if mods.iter().any(|(n, _)| n.eq_ignore_ascii_case(&name)) { continue; }
        let data = std::fs::read(&path).expect("read image");
        let img = Image::load(&data).unwrap_or_else(|e| panic!("{name}: {e}"));
        for (_, imp) in &img.imports {
            let dll = imp.split('!').next().unwrap();
            if builtin.iter().any(|b| b.eq_ignore_ascii_case(dll)) { continue; }
            // service libraries the GDK ships beside an app (HTTP, curl, PIX markers) stay the runtime's: offline,
            // their calls fail, nothing leaves the machine
            const RUNTIME: [&str; 3] = ["libhttpclient.dll", "xcurl.dll", "winpixeventruntime.dll"];
            if RUNTIME.contains(&dll.to_ascii_lowercase().as_str()) { continue; }
            let dll = if crt_private(dll) { "vcruntime140.dll" } else { dll };
            if let Some(file) = listing.iter().find(|f| f.eq_ignore_ascii_case(dll)) {
                queue.push((file.clone(), dir.join(file))); // a DLL the app ships: lifted with it
            } else if let Some((host, guest, file)) = dll_dirs.iter().find_map(|(h, g, l)| l.iter().find(|f| f.eq_ignore_ascii_case(dll)).map(|f| (h, g, f))) {
                queue.push((format!("{guest}/{file}"), host.join(file))); // a DLL of the image's system folder
            }
        }
        mods.push((name, img));
    }
    if eager == 0 { eager = mods.len(); }
    if mods[0].1.dos { mods[0].1.add_hmi_drivers(dir); }
    let bits = mods[0].1.bits;
    if let Some((name, m)) = mods.iter().find(|(_, m)| m.bits != bits) {
        panic!("{name}: a {}-bit image in a {bits}-bit app (32- and 64-bit images cannot be lifted together)", m.bits);
    }
    // where each image goes in guest memory (see docs/memory.md): the exe at 0x10000000 (or --base), the DLLs after it
    let first = args.iter().position(|a| a == "--base").map(|i| u64::from_str_radix(args[i + 1].trim_start_matches("0x"), 16).expect("--base hex"));
    let after = |m: &Image| (m.base + m.size + 0x10_FFFF) & !0xF_FFFF; // a 1 MiB gap between images
    if first.is_none() && mods.iter().any(|(_, m)| m.fixed) {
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
            if crt_private(dll) {
                // (its memory and string functions stay the runtime's, as those of ucrtbase it has with them)
                let name = name.strip_prefix("_o_").unwrap_or(name);
                let own = lower.iter().position(|n| n == "vcruntime140.dll").and_then(|k| mods[k].1.exports.iter().find(|(n, _, _)| n == name)).filter(|_| !name.starts_with("mem") && !name.starts_with("str"));
                if let Some(e) = own { resolved.insert(*slot, e.2); }
                continue;
            }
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
        img.ordered.extend(m.ordered.iter());
        img.imports.extend(m.imports.iter().cloned());
        img.exports.extend(m.exports.iter().cloned());
        img.ranges.extend(m.ranges.iter().cloned());
        img.relocs.extend(m.relocs.iter().copied());   // (discover32 takes relocated pointers as candidates)
        img.seeds.extend(m.seeds.iter().copied());
    }
    img.seeds.sort();
    img.seeds.dedup();
    if bits == 32 {
        img.relocs.sort_unstable();   // (relocated searches them)
        img.moved = mods.iter().filter(|(_, m)| m.base != m.orig_base && !m.relocs.is_empty()).map(|(_, m)| (m.base, m.base + m.size)).collect();
    }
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
        // --entry <hex>: function starts the lifter is told of (a recipe's `entries`)
        for (i, _) in args.iter().enumerate().filter(|(_, a)| *a == "--entry") {
            if let Some(e) = args.get(i + 1).and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok()) { if img.is_code(e) { entries.insert(e); } }
        }
        // code addresses stored in data (function pointer tables, vtables). A static Linux program's switches are
        // tables of absolute addresses in data too: their slots, once a jump through them is found, are no
        // function's entry, and the functions are found again without them (else every case would be a function
        // of its own and the loop around the switch a recursion)
        let roots = entries.clone();
        let mut slots: BTreeSet<u64> = BTreeSet::new();
        for _pass in 0..3 {
            entries = roots.clone();
            for (va, d, _) in &img.sections {
                if img.is_code(*va) {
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
                let known = entries.clone();
                for &e in &entries.clone() {
                    let (f, calls, _) = decode_func(&img, e, &known);
                    entries.extend(calls.into_iter().filter(|t| img.is_code(*t)));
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
    if bits == 32 && !img.dos && !img.elf {
        let (fields, first) = written_fields(&img, &funcs);
        if !fields.is_empty() || first > 0 { eprintln!("self-modifying code: {} fields written over, read from memory where no line here says otherwise; {first} instructions' first bytes written, not followed", fields.len()); }
        img.patched = fields;
    }
    // a fallthrough into another function's entry is emitted as a call to it: make sure it exists
    let cut = found32.as_ref().map(|f| &f.hard).unwrap_or(&entries);
    // the entries a jump passes the flags to (LF4); a DOS program passes them to every function already
    let fl_in = if img.dos { BTreeSet::new() } else { flags_in(&funcs, &entries, cut) };
    if std::env::var_os("LIFTER_LIST_FLAGS").is_some() { for e in &fl_in { eprintln!("flags in at 0x{e:x}"); } }
    let mut em = Emit { bound: &resolved, trace_pc: args.iter().any(|a| a == "--trace-pc"), img: &img, unimpl: BTreeMap::new(), avx: 0, unresolved: 0, cut, flags_in: &fl_in, counted: BTreeSet::new(), unresolved_at: BTreeSet::new(), pointer_jumps: BTreeSet::new(), in_order: [0; 2], rare: None, again: [0; 3], lazy: None };
    if std::env::var_os("LIFTER_AGAIN_ALL").is_none() && !img.dos && again_span() != 0 { em.rare = Some(rare_funcs(&funcs, cut)); }
    let _ = em.img;
    let parts: usize = args.iter().position(|a| a == "--split").map(|i| args[i + 1].parse().expect("--split N")).unwrap_or(1).max(1);
    // (a 64-bit app's files stay as they were: cpu.h takes GUEST_BITS as 64 when it is not defined)
    // (LIFTED_CODE: guest memory as the runtime's own code cannot see it, rt/cpu.h GM)
    // (--ordered, a recipe's cpu.ordered: ORDERED_CODE, the compiler keeps each load and store in its place, rt/cpu.h GMQ)
    let header = format!("#define LIFTED_CODE 1\n{}{}#include \"cpu.h\"\n", if args.iter().any(|a| a == "--ordered") { "#define ORDERED_CODE 1\n" } else { "" }, if bits == 32 { "#define GUEST_BITS 32\n" } else { "" });
    // (32-bit code's landing pads: stubs, below)
    let stubs: BTreeSet<u64> = if bits == 32 && !img.dos {
        let own: BTreeSet<u64> = funcs.iter().flat_map(|(e, f)| std::iter::once(*e).chain(f.alts.iter().copied())).collect();
        funcs.values().flat_map(|f| f.pads.iter().copied()).chain(found32.iter().flat_map(|f| f.pads.iter().copied())).filter(|p| !own.contains(p) && !cut.contains(p)).collect()
    } else { BTreeSet::new() };
    let table: BTreeSet<u64> = entries.union(&stubs).copied().collect();
    let mut bodies: Vec<String> = vec![header.clone(); parts];
    // (the first file has the table of them all, so it declares them all; another declares what it names, below)
    for e in &table { writeln!(bodies[0], "void f_{e:x}(Cpu*c);").unwrap(); }
    let mut total = 0;
    let mut sizes = vec![0usize; parts];
    // a large app (32 files and up): a function's file follows from its address, so a change of the lifter that touches a
    // few functions changes a few files, and tools/build-app.sh compiles those alone. The others go to the smallest file
    let by_address = parts >= 32;
    for (e, f) in &funcs {
        total += f.insns.len();
        // a Linux app's sigsetjmp is its setjmp (no signal is ever delivered, so there is no mask to keep) and its
        // longjmp is the runtime's: it resumes in the lifted function that called setjmp (rt/linux-x64/jump.c)
        let body = match img.jumps.get(e) {
            Some(2) if img.jumps.values().any(|k| *k == 1) => format!("void f_{e:x}(Cpu*__restrict c){{f_{:x}(c);}}\n", img.jumps.iter().find(|(_, k)| **k == 1).unwrap().0),
            Some(3) => format!("void f_{e:x}(Cpu*__restrict c){{rt_longjmp(c);}}\n"),
            _ => em.func(*e, f, &entries),
        };
        // (a body in parts: each part may go to another file)
        for (n, piece) in body.split(PIECE).enumerate() {
            let k = if by_address { file_of(*e, n, parts) } else { (0..parts).min_by_key(|&k| sizes[k]).unwrap() };
            sizes[k] += piece.len();
            bodies[k].push_str(piece);
        }
    }
    // 32-bit code's landing pads (eh32.rs, and where a setjmp returns): a jump to one, from the C runtime's code
    // that ends a catch or a longjmp, finds the lifted function to go on in by the stack (rt_land32: the innermost
    // landing whose frame holds the address given, ESP, or what an `__except` block is about to load into ESP)
    for p in &stubs {
        let at_frame = img.bytes(*p).map(|b| Decoder::with_ip(32, &b[..b.len().min(16)], *p, DecoderOptions::NONE).decode())
            .filter(|i| i.mnemonic() == Mnemonic::Mov && i.op0_kind() == OpKind::Register && i.op0_register() == Register::ESP && i.op1_kind() == OpKind::Memory && i.memory_base() == Register::EBP && i.memory_index() == Register::None)
            .map(|i| i.memory_displacement32() as i32);
        let x = match at_frame { Some(d) => format!("M32((u32)(R[RBP]+({d})))"), None => "(u32)R[RSP]".into() };
        writeln!(bodies[0], "void f_{p:x}(Cpu*__restrict c){{rt_land32(c,0x{p:x}u,{x});}}").unwrap();
    }
    if bits == 32 && !img.dos {
        let eh = eh32::eh32(&img);
        if !eh.infos.is_empty() || !eh.scopes.is_empty() || !stubs.is_empty() {
            let held: BTreeSet<u64> = funcs.values().flat_map(|f| f.pads.iter().copied()).collect();
            eprintln!("exceptions: {} C++ function tables of MSVC ({} try blocks, {} catch blocks; {} handler thunks), {} scope tables of __try ({} of _except_handler4; {} __except blocks), {} calls of _CxxThrowException, {} functions with DWARF landing pads (MinGW)",
                eh.infos.len(), eh.infos.values().map(|f| f.tries).sum::<usize>(), eh.infos.values().map(|f| f.handlers.len()).sum::<usize>(), eh.thunks,
                eh.scopes.len(), eh.scopes.values().filter(|s| s.eh4).count(), eh.scopes.values().map(|s| s.pads.len()).sum::<usize>(), eh.throws, eh.dwarf.len());
            eprintln!("  {} landing pads (where a catch, an __except or a longjmp goes on) in {} functions, which register a landing each time they are entered; {} more in no lifted function (resuming at one stops the app)",
                held.len(), funcs.values().filter(|f| !f.pads.is_empty()).count(), eh.pads.difference(&held).count());
        }
    }
    let mut out = std::mem::take(&mut bodies[0]);
    // dispatch table for indirect calls, sorted by guest address
    writeln!(out, "const unsigned fn_count={};", table.len()).unwrap();
    writeln!(out, "const u64 fn_addrs[]={{{}}};", table.iter().map(|e| format!("0x{e:x}ull")).collect::<Vec<_>>().join(",")).unwrap();
    writeln!(out, "void(*const fn_ptrs[])(Cpu*)={{{}}};", table.iter().map(|e| format!("f_{e:x}")).collect::<Vec<_>>().join(",")).unwrap();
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
    // the modules: each image's bytes stay in the user's file; the runtime copies them in and applies relocations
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
    for b in &mut bodies[1..] {
        let named = declarations(&b[header.len()..], &table);
        b.insert_str(header.len(), &named);
    }
    // a part is rewritten only when it changed, so an unchanged part is not compiled again
    let write = |path: &str, text: &str| {
        if std::fs::read(path).map(|old| old != text.as_bytes()).unwrap_or(true) {
            std::fs::write(path, text).expect("write output");
        }
    };
    write(&args[2], &out);
    let stem = args[2].strip_suffix(".c").unwrap_or(&args[2]).to_string();
    for k in parts..64 {
        let _ = std::fs::remove_file(format!("{stem}_{k}.c"));
        let _ = std::fs::remove_file(format!("{stem}_{k}.c.o"));
    }
    for (k, b) in bodies.iter().enumerate().skip(1) {
        write(&format!("{stem}_{k}.c"), b);
    }
    // what a build needs to know about the app, for the shell: the guest's width and where its images are
    write(&format!("{stem}.env"), &format!("GUEST_BITS={bits}\nIMAGE_LOW=0x{image_low:x}\nIMAGE_HIGH=0x{image_high:x}\nFIXED_BASE={}\nOS={}\n", u32::from(mods.iter().any(|(_, m)| m.fixed)), if img.elf { "linux" } else if img.ps5 { "ps5" } else if img.dos { "dos" } else { "windows" }));

    if let Some(found) = &found32 {
        census32(&img, &mods, found, &funcs, &em, resolved.len());
        return;
    }
    let missing: u32 = em.unimpl.values().sum();
    if img.elf {
        eprintln!("lifted {} functions ({} named by the symbols and the unwind tables) in a Linux program, {} instructions", entries.len(), img.seeds.len(), total);
    } else {
        eprintln!("lifted {} functions ({} from the exception tables) in {} images, {} instructions, {} imports ({} between the images)", entries.len(), img.pdata.len(), mods.len(), total, img.imports.len(), resolved.len());
    }
    if img.ordered.is_empty() && em.in_order != [0, 0] { eprintln!("{} movs with a DS prefix: atomic loads and stores", em.in_order[0]); }
    if !img.ordered.is_empty() {
        eprintln!("{} instructions whose order other threads rely on (the images' volatile metadata): {} atomic loads and stores, {} between fences", img.ordered.len(), em.in_order[0], em.in_order[1]);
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
fn extra(i: &Instruction, elf: bool) -> Option<String> {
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
            format!("{{u{bits} t=LK_XCHG(ATOM{bits}({}),({}));{}}}", ea(i), rreg(i.op_register(rn)), wreg(i.op_register(rn), "t"))
        }
        M::Xadd if mem0 => format!("{{u{bits} b={};u{bits} o=LK_FETCH(add,ATOM{bits}({}),b);(void)add{bits}(&f,o,b,0);{}}}", rreg(i.op_register(1)), ea(i), wreg(i.op_register(1), "o")),
        // the source is written before the destination, as the CPU does (SRC = DEST, then DEST = SRC + DEST): with one
        // register for both, `xadd ecx, ecx`, the register ends with the sum
        M::Xadd => format!("{{u{bits} a={},b={};{}{}}}", rd(i, 0), rd(i, 1), wreg(i.op_register(1), "a"), wr(i, 0, &format!("add{bits}(&f,a,b,0)"))),
        M::Cmpxchg => {
            let acc = match bits { 8 => Register::AL, 16 => Register::AX, 32 => Register::EAX, _ => Register::RAX };
            if mem0 {
                format!("{{u{bits} e={},o=e;u8 ok=LK_CAS(ATOM{bits}({}),&o,({}));(void)sub{bits}(&f,e,o,0);if(!ok){{{}}}}}", rreg(acc), ea(i), rreg(i.op_register(1)), wreg(acc, "o"))
            } else {
                format!("{{u{bits} e={},o={};(void)sub{bits}(&f,e,o,0);if(f.zf){{{}}}else{{{}}}}}", rreg(acc), rd(i, 0), wr(i, 0, &rd(i, 1)), wreg(acc, "o"))
            }
        }
        // compared and exchanged in two halves under one of the runtime's locks for 16-byte lines (rt/cpu.h X16_LOCK):
        // wasm has no 16-byte atomic, and an app's threads run at once (fixtures/memory64 counts four of them)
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
            format!("{{u{bits} b=(u{bits}){b};u{bits} o=LK_FETCH({op},ATOM{bits}({}),b);{keep_cf}(void){fl};{restore}}}", ea(i))
        }
        M::Mfence | M::Lfence | M::Sfence => "__atomic_thread_fence(5);".into(),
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
                    format!("{{u64 n={bit};u{bits} o=LK_FETCH({op},ATOM{bits}({addr}),{arg});f.cf=(o>>n)&1;}}")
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
            let n = if is_imm(i.op_kind(2)) && PATCH.with(|p| p.get())[2] != 0 { format!("({}&31)", rd(i, 2)) }   // (a count the program writes)
                else if is_imm(i.op_kind(2)) { format!("{}", i.immediate(2) & (if bits == 64 { 63 } else { 31 })) } else { format!("(R[1]&{})", if bits == 64 { 63 } else { 31 }) };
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
            let v = if m == M::Fisttp { format!("fint(FX_TRUNC(ST(0)),{b})") } else { format!("fist(c,ST(0),{b})") };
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
        M::Roundps | M::Roundpd => format!("X[{}]={}({},{},c->mxcsr);", xd(), format!("{m:?}").to_lowercase(), xsrc(i), i.immediate(2)),
        M::Roundss => {
            let src = if i.op_kind(1) == OpKind::Register { format!("X[{}].ps[0]", i.op_register(1).number()) } else { format!("MF32({})", ea(i)) };
            format!("X[{}].ps[0]=sse_roundf({src},{},c->mxcsr);", xd(), i.immediate(2))
        }
        M::Roundsd => {
            let src = if i.op_kind(1) == OpKind::Register { format!("X[{}].pd[0]", i.op_register(1).number()) } else { format!("MF64({})", ea(i)) };
            format!("X[{}].pd[0]=sse_round({src},{},c->mxcsr);", xd(), i.immediate(2))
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
        M::Pcmpistri | M::Pcmpestri | M::Pcmpistrm | M::Pcmpestrm | M::Pcmpestri64 | M::Pcmpestrm64 => {
            let imm = i.immediate(2) as u8;
            let wide = matches!(m, M::Pcmpestri64 | M::Pcmpestrm64);
            let (la, lb) = if matches!(m, M::Pcmpestri | M::Pcmpestrm | M::Pcmpestri64 | M::Pcmpestrm64) {
                if wide { ("(s64)R[0]".to_string(), "(s64)R[2]".to_string()) } else { ("(s64)(s32)R[0]".to_string(), "(s64)(s32)R[2]".to_string()) }
            } else { ("-1".to_string(), "-1".to_string()) };
            let abs = |x: &str| if x == "-1" { x.to_string() } else { format!("({x}<0?-{x}:{x})") };
            let r = format!("pcmpstr(&f,X[{}],{},{},{},{imm})", xd(), xsrc(i), abs(&la), abs(&lb));
            if matches!(m, M::Pcmpistri | M::Pcmpestri | M::Pcmpestri64) { format!("{{u32 r={r};R[1]=pcmpstri(r,{imm});}}") } else { format!("{{u32 r={r};X[0]=pcmpstrm(r,{imm});}}") }
        }
        M::Rdsspq | M::Rdsspd => wr(i, 0, "0"), // no shadow stack: reads as 0, as when CET is off
        M::Movntdq | M::Movntps | M::Movntpd | M::Movntdqa => format!("{}=VV({});", xmm_op(i, 0), xmm_op(i, 1)),
        M::Movnti => wr(i, 0, &rd(i, 1)),
        M::Cvttsd2si | M::Cvttss2si | M::Cvtsd2si | M::Cvtss2si => {
            let src = if i.op_kind(1) == OpKind::Register {
                format!("(double)X[{}].{}[0]", i.op_register(1).number(), if matches!(m, M::Cvttsd2si | M::Cvtsd2si) { "pd" } else { "ps" })
            } else if matches!(m, M::Cvttsd2si | M::Cvtsd2si) { format!("MF64({})", ea(i)) } else { format!("(double)MF32({})", ea(i)) };
            let v = if matches!(m, M::Cvtsd2si | M::Cvtss2si) { format!("sse_rint({src},c->mxcsr)") } else { src };
            let b = i.op_register(0).size() * 8;
            wreg(i.op_register(0), &format!("cvt_f2i{b}({v})"))
        }
        M::Cvtdq2ps => format!("{{V s={};__asm__(\"\":\"+r\"(s.d));for(int k=0;k<4;k++)X[{d}].ps[k]=(float)s.sd[k];}}", xsrc(i), d = xd()),
        M::Cvttpd2dq => format!("{{V s={};X[{d}].sd[0]=cvt_f2i32(s.pd[0]);X[{d}].sd[1]=cvt_f2i32(s.pd[1]);X[{d}].q[1]=0;}}", xsrc(i), d = xd()),
        M::Cvtpd2dq => format!("X[{}]=cvtpd2dq({},c->mxcsr);", xd(), xsrc(i)),
        M::Cvttps2dq => format!("{{V s={};for(int k=0;k<4;k++)X[{d}].sd[k]=cvt_f2i32(s.ps[k]);}}", xsrc(i), d = xd()),
        M::Cvtps2dq => format!("X[{}]=cvtps2dq({},c->mxcsr);", xd(), xsrc(i)),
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
    if let Some(fi) = fh3_info(img, handler, ib, data) { return msvc_continuations(img, ib, fi, &held); }
    // FH4 (__CxxFrameHandler4, the default of current MSVC for x64): the compressed FuncInfo4 names each catch's
    // continuations itself; the funclets' own `lea rax,[continuation]` are read as for FH3 too
    if handler_is(img, handler, "__CxxFrameHandler4") {
        let Some(fi) = img.u32(data).map(|r| ib + u64::from(r)) else { return vec![] };
        let Some(f) = fh4(img, ib, fi, entry) else { return vec![] };
        let mut out: Vec<u64> = f.continuations.into_iter().filter(|&x| holds(x)).collect();
        for x in funclet_continuations(img, &f.handlers, &held) { if !out.contains(&x) { out.push(x); } }
        return out;
    }
    // __C_specific_handler: a scope table; jump targets are the __except blocks
    if let Some(scopes) = scope_table(img, handler, ib, data, &held) { return scopes.into_iter().map(|(_, j)| j).filter(|&j| j != 0).collect(); }
    gcc_lsda(img, data, entry, end).unwrap_or_default()
}
/// FH3's FuncInfo (magic, max state, unwind map, try blocks {low, high, catch high, catches, handlers}, ...) of a
/// function whose handler's data is at `data`: by the handler's name when the C++ runtime is a DLL's. An image with the
/// runtime linked into it (/MT) has a handler with no name: the FuncInfo says what it is by its magic number, and every
/// table it names must be there.
fn fh3_info(img: &Image, handler: u64, ib: u64, data: u64) -> Option<u64> {
    let fi = ib + u64::from(img.u32(data)?);
    if !(0x19930520..=0x19930522).contains(&img.u32(fi)?) { return None; }
    if ["__CxxFrameHandler3", "__GSHandlerCheck_EH"].iter().any(|n| is_import_thunk(img, handler, n)) { return Some(fi); }
    let table = |count: u64, at: u64, size: u64| -> Option<bool> {
        let (n, t) = (u64::from(img.u32(fi + count)?), img.u32(fi + at)?);
        Some(if n == 0 { t == 0 } else { n <= 0xFFFF && t != 0 && img.u32(ib + u64::from(t) + n * size - 4).is_some() })
    };
    (table(4, 8, 8)? && table(12, 16, 20)?).then_some(fi)
}
/// __C_specific_handler's scope table at `data`, the pairs {filter or __finally block, __except block or 0}: by the
/// handler's name, or (the handler linked into the image) when every scope is a range of the function with a filter that
/// is code, or 1 for "always"
fn scope_table(img: &Image, handler: u64, ib: u64, data: u64, held: &[(u64, u64)]) -> Option<Vec<(u64, u64)>> {
    let n = u64::from(img.u32(data)?);
    let named = is_import_thunk(img, handler, "__C_specific_handler");
    if !named && !(1..=4096).contains(&n) { return None; }
    let mut out = Vec::new();
    for k in 0..n.min(4096) {
        let at = |o: u64| img.u32(data + 4 + 16 * k + o).map(u64::from);
        let (Some(begin), Some(end), Some(filter), Some(jump)) = (at(0), at(4), at(8), at(12)) else { if named { break } else { return None } };
        let (b, e) = (ib + begin, ib + end);
        let ok = begin < end && held.iter().any(|&(x, y)| b >= x && e <= y) && if filter == 1 { jump != 0 } else { img.is_code(ib + filter) } && (jump == 0 || img.is_code(ib + jump));
        if !named && !ok { return None; }
        out.push((if filter > 1 { ib + filter } else { 0 }, if jump != 0 { ib + jump } else { 0 }));
    }
    Some(out)
}
/// Where a jump an incremental link put in front of a function (`jmp rel32`, in a table of such) leads: the function
fn past_link_jump(img: &Image, at: u64) -> u64 {
    match img.bytes(at) { Some(b) if b.len() >= 5 && b[0] == 0xE9 => (at + 5).wrapping_add(i32::from_le_bytes([b[1], b[2], b[3], b[4]]) as i64 as u64), _ => at }
}
/// The functions an MSVC throw site's ThrowInfo names (`lea rdx,[ThrowInfo]` before the call to
/// _CxxThrowException): the thrown type's destructor and each catchable type's copy constructor, as image-
/// relative addresses vcruntime calls. ThrowInfo: attributes, destructor, forward compat, catchable type array
/// (count, types); CatchableType: properties, type, displacement (12), size, copy function.
fn throw_info_functions(img: &Image, insns: &BTreeMap<u64, Instruction>, call: &Instruction) -> Vec<u64> {
    let mut out = Vec::new();
    let Some(lea) = insns.range(..call.ip()).rev().take(8).map(|(_, i)| i).find(|i| i.mnemonic() == Mnemonic::Lea && i.op0_register() == Register::RDX && i.is_ip_rel_memory_operand()) else { return out };
    let ti = lea.ip_rel_memory_address();
    let ib = img.base_of(call.ip());
    if !is_import_thunk(img, call.near_branch_target(), "_CxxThrowException") && call.op0_kind() != OpKind::Memory && !is_throw_info(img, ib, ti) { return out; }
    let mut add = |r: Option<u32>| if let Some(r) = r.filter(|&r| r != 0) { let a = ib + u64::from(r); if img.is_code(a) { out.push(a); } };
    add(img.u32(ti + 4));
    if let Some(cta) = img.u32(ti + 12).filter(|&r| r != 0).map(|r| ib + u64::from(r)) {
        for k in 0..img.u32(cta).unwrap_or(0).min(64) as u64 {
            if let Some(ct) = img.u32(cta + 4 + 4 * k).map(|r| ib + u64::from(r)) { add(img.u32(ct + 24)); }
        }
    }
    out
}
/// A ThrowInfo by its contents, for a throw through a _CxxThrowException linked into the image, which has no name: its
/// catchable types are there, and each has a type descriptor whose decorated name begins with a dot
fn is_throw_info(img: &Image, ib: u64, ti: u64) -> bool {
    let code_or_none = |r: Option<u32>| r.is_some_and(|r| r == 0 || img.is_code(ib + u64::from(r)));
    if !img.u32(ti).is_some_and(|a| a < 32) || !code_or_none(img.u32(ti + 4)) || !code_or_none(img.u32(ti + 8)) { return false; }
    let Some(cta) = img.u32(ti + 12).filter(|&r| r != 0).map(|r| ib + u64::from(r)) else { return false };
    let n = img.u32(cta).unwrap_or(0);
    (1..=64).contains(&n) && (0..u64::from(n)).all(|k| {
        let Some(ct) = img.u32(cta + 4 + 4 * k).filter(|&r| r != 0).map(|r| ib + u64::from(r)) else { return false };
        let Some(td) = img.u32(ct + 4).filter(|&r| r != 0).map(|r| ib + u64::from(r)) else { return false };
        code_or_none(img.u32(ct + 24)) && img.bytes(td + 16).is_some_and(|b| b.first() == Some(&b'.'))
    })
}
/// The catch funclets FH3's FuncInfo lists for the function at `entry` (vcruntime calls them by address), and the
/// filters and __finally blocks of a scope table
fn msvc_funclets(img: &Image, entry: u64) -> Vec<u64> {
    let mut out = Vec::new();
    let (Some(&info), Some(h)) = (img.unwind.get(&entry), unwind_handler(img, entry)) else { return out };
    let Some(b) = img.bytes(info) else { return out };
    let ib = img.base_of(entry);
    let data = info + 4 + 2 * ((b[2] as u64 + 1) & !1) + 4;
    let Some(raw) = img.u32(data).map(|r| ib + u64::from(r)) else { return out };
    if handler_is(img, h, "__CxxFrameHandler4") {
        let fi = raw;
        if let Some(f) = fh4(img, ib, fi, entry) { out.extend(f.actions.into_iter().chain(f.handlers).filter(|&a| img.is_code(a))); }
        return out;
    }
    let Some(fi) = fh3_info(img, h, ib, data) else {
        let held = func_ranges(img, entry).or_else(|| img.pdata.get(&entry).map(|&e| vec![(entry, e)])).unwrap_or_default();
        out.extend(scope_table(img, h, ib, data, &held).unwrap_or_default().into_iter().map(|(f, _)| f).filter(|&f| f != 0 && img.is_code(f)));
        return out;
    };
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
        let mut ip = past_link_jump(img, start);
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
/// Each catch funclet of FH3's FuncInfo, decoded up to its `ret`: the continuations it can return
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
            let mut ip = past_link_jump(img, ib + u64::from(rva));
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
    static FAMILIES: std::sync::OnceLock<(u64, Families)> = std::sync::OnceLock::new();
    let find = || {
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
    };
    let key = img.text.first().map_or(0, |t| t.0);
    let f = FAMILIES.get_or_init(|| (key, find()));
    if f.0 == key { return &f.1; }
    // another image than the first one asked for: a unit test's (each its own); not kept
    Box::leak(Box::new(find()))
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
    let (roots, _) = families(img);
    let (&chunk, &end) = img.pdata.range(..=ip).next_back()?;
    if ip >= end { return None; }
    family_code(img, *roots.get(&chunk)?)
}
/// The code of the function whose exception-table entry starts at `root` and of its chained chunks: decoded from the
/// root through its branches, then swept over each range
fn family_code(img: &Image, root: u64) -> Option<std::sync::Arc<BTreeMap<u64, Instruction>>> {
    static CTX: std::sync::Mutex<BTreeMap<u64, std::sync::Arc<BTreeMap<u64, Instruction>>>> = std::sync::Mutex::new(BTreeMap::new());
    if let Some(c) = CTX.lock().unwrap().get(&root) { return Some(c.clone()); }
    let family = &func_ranges(img, root)?;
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
/// 64-bit: the setjmps (MSVC's compiler calls `__intrinsic_setjmp`; MinGW's headers `_setjmp` and `_setjmpex`); a call
/// to one returns twice, the second time from a longjmp, so its return address is a landing pad
const SETJMP64: [&str; 4] = ["__intrinsic_setjmp", "_setjmp", "setjmp", "_setjmpex"];
/// 64-bit: is the code at `at` a setjmp linked into the image (MSVC's C runtime with /MT)? Known by what it does: from its
/// first instruction on it only stores registers, each at its place in the documented _JUMP_BUFFER at rcx (the frame in
/// rdx at 0, rbx at 8, rbp at 18h, rsi, rdi, r12 to r15 up to 48h), and it returns
fn is_own_setjmp64(img: &Image, at: u64) -> bool {
    const PLACES: [(Register, u64); 9] = [(Register::RDX, 0), (Register::RBX, 8), (Register::RBP, 0x18), (Register::RSI, 0x20), (Register::RDI, 0x28), (Register::R12, 0x30), (Register::R13, 0x38), (Register::R14, 0x40), (Register::R15, 0x48)];
    let Some(b) = img.bytes(at) else { return false };
    if !b.starts_with(&[0x48, 0x89, 0x11]) { return false }   // mov [rcx], rdx
    let mut found = 0u32;
    for i in Decoder::with_ip(64, &b[..b.len().min(256)], at, DecoderOptions::NONE).iter().take(48) {
        if i.is_invalid() { return false }
        match i.flow_control() { FlowControl::Next => {} FlowControl::Return => return found == (1 << PLACES.len()) - 1, _ => return false }
        if i.mnemonic() == Mnemonic::Mov && i.op0_kind() == OpKind::Memory && i.op1_kind() == OpKind::Register && i.memory_base() == Register::RCX && i.memory_index() == Register::None {
            if let Some(k) = PLACES.iter().position(|(r, d)| *r == i.op1_register() && *d == i.memory_displacement64()) { found |= 1 << k; }
        }
    }
    false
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
    /// A file declares the lifted functions its code names, once each and in the order of their addresses; not a part of
    /// another name, and not an address that is no function
    #[test]
    fn a_file_declares_what_it_names() {
        let table: BTreeSet<u64> = [0x1000, 0x10ab, 0x2000, 0x3000].into();
        let code = "void f_2000(Cpu*__restrict c){f_10ab(c);f_2000(c);rt_f_3000(c);b_1000(c,0x1000ull);f_4000(c);}\n";
        assert_eq!(declarations(code, &table), "void f_10ab(Cpu*c);\nvoid f_2000(Cpu*c);\n");
        assert_eq!(declarations("", &table), "");
    }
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
    /// A 64-bit switch whose bound is on a branch decoded after its jump, as in GOG's steam_api64 (a JSON lexer's MSVC
    /// two-level switch), written again here by hand: `cmp eax,0xa; jne L; ...; jmp J; L: cmp ecx,0x2f; ja default;
    /// J: movsxd; movzx eax,byte [rdi+rax+itab]; mov ecx,[rdi+rax*4+tab]; add rcx,rdi; jmp rcx`. The decoder reaches
    /// the jump through `jmp J` first. Indexes 0..10 of the index table go to cases 0 and 1, 11..47 to cases 2 and 3:
    /// read when the jump was decoded, the table took its bound from `cmp eax,0xa` and had cases 0 and 1 only; read
    /// again once the function is decoded, it has all four
    #[test]
    fn a_table_bounded_on_a_branch_decoded_after_its_jump() {
        let code = "488d3df9efffff89c88d480183f80a750431d2eb0583f92f772f4863c10fb68407001100008b8c87401100004801f9ffe1\
                    b800000000c3b801000000c3b802000000c3b803000000c3b8ffffffffc3";
        let mut text: Vec<u8> = (0..code.len()).step_by(2).map(|i| u8::from_str_radix(&code[i..i + 2], 16).unwrap()).collect();
        text.resize(0x100, 0xcc);
        text.extend((0..48u8).map(|k| if k < 11 { k & 1 } else { 2 + (k & 1) }));   // the index table, at RVA 0x1100
        text.resize(0x140, 0xcc);
        for case in [0x1031u32, 0x1037, 0x103d, 0x1043] { text.extend(case.to_le_bytes()); }   // the cases' RVAs, at 0x1140
        let (base, n) = (0x1_4000_0000u64, text.len() as u64);
        let f = base + 0x1000;
        let img = Image { bits: 64, base, entry: f, sections: vec![(f, text, n)], raw: vec![0x400], dirs: vec![(0, 0); 16], stack_reserve: 1 << 20,
            fixed: false, orig_base: base, text: vec![(f, f + n)], pdata: BTreeMap::from([(f, f + n)]), unwind: BTreeMap::new(), imports: Vec::new(),
            relocs: Vec::new(), size: 0x2000, is_dll: false, exports: Vec::new(), ranges: vec![(base, base + 0x2000)], elf: false, seeds: Vec::new(),
            moved: Vec::new(), jumps: BTreeMap::new(), ordered: BTreeSet::new(), ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false,
            dos_fixups: Vec::new(), dos_stack: 0 };
        let (func, _, _) = decode_func(&img, f, &BTreeSet::from([f]));
        let cases: BTreeSet<u64> = func.tables.get(&(f + 0x2f)).expect("the jump's table").iter().copied().collect();
        assert_eq!(cases, BTreeSet::from([f + 0x31, f + 0x37, f + 0x3d, f + 0x43]));
    }
    /// 32-bit code that writes over its own: `span` has an `and`, a `shr` and a `mov al,[..]` whose immediates and
    /// displacement `set` writes at fixed addresses. The three fields are found, a store to data is none, and one to
    /// an instruction's first byte is counted
    #[test]
    fn fields_the_code_writes_over() {
        // 401000: mov eax,[esp+4]; and eax,0xdeadbeef; shr eax,0xff; mov al,[eax+0xdeadbeef]; ret; int3 ...
        let mut text = hex("8b44240425efbeaddec1e8ff8a80efbeaddec3");
        text.resize(0x20, 0xcc);
        // 401020: mov [401005],eax; mov byte [40100b],cl; mov [40100e],edx; mov [402000],eax; mov byte [401012],0x90; ret
        text.extend(hex("a305104000880d0b10400089150e104000a300204000c6051210400090c3"));
        let (base, n) = (0x40_0000u64, text.len() as u64);
        let f = base + 0x1000;
        let img = Image { bits: 32, base, entry: f, sections: vec![(f, text, n)], raw: vec![0x400], dirs: vec![(0, 0); 16], stack_reserve: 1 << 20,
            fixed: true, orig_base: base, text: vec![(f, f + n)], pdata: BTreeMap::new(), unwind: BTreeMap::new(), imports: Vec::new(),
            relocs: Vec::new(), size: 0x3000, is_dll: false, exports: Vec::new(), ranges: vec![(base, base + 0x3000)], elf: false, seeds: Vec::new(), moved: Vec::new(),
            jumps: BTreeMap::new(), ordered: BTreeSet::new(), ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false,
            dos_fixups: Vec::new(), dos_stack: 0 };
        let entries = BTreeSet::from([f, f + 0x20]);
        let funcs: BTreeMap<u64, Func> = entries.iter().map(|&e| (e, decode_func(&img, e, &entries).0)).collect();
        assert_eq!(written_fields(&img, &funcs), (BTreeSet::from([f + 5, f + 0xb, f + 0xe]), 1));
    }
    /// an immediate that is the only operand has its own size (it was asked of itself, for ever, once one was written over)
    #[test]
    fn the_size_of_a_lone_immediate() {
        for (h, n) in [("6844332211", 4), ("6a11", 4), ("66683322", 2), ("e680", 1)] {
            let b = hex(h); let i = iced_x86::Decoder::with_ip(32, &b, 0x401000, iced_x86::DecoderOptions::NONE).decode();
            assert_eq!(opsize(&i, 0), n, "{i}");
        }
    }
    fn hex(h: &str) -> Vec<u8> { (0..h.len()).step_by(2).map(|i| u8::from_str_radix(&h[i..i + 2], 16).unwrap()).collect() }
    /// A 32-bit PE at 0x400000 of one section, at 0x401000, where its entry is, with relocations at `relocs`
    fn image32(text: Vec<u8>, relocs: Vec<u64>) -> Image {
        let (base, f, n) = (0x40_0000u64, 0x40_1000u64, text.len() as u64);
        Image { bits: 32, base, entry: f, sections: vec![(f, text, n)], raw: vec![0x400], dirs: vec![(0, 0); 16], stack_reserve: 1 << 20,
            fixed: false, orig_base: base, text: vec![(f, f + n)], pdata: BTreeMap::new(), unwind: BTreeMap::new(), imports: Vec::new(),
            relocs, size: 0x2000, is_dll: false, exports: Vec::new(), ranges: vec![(base, base + 0x2000)], elf: false, seeds: Vec::new(), moved: Vec::new(),
            jumps: BTreeMap::new(), ordered: BTreeSet::new(), ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false,
            dos_fixups: Vec::new(), dos_stack: 0 }
    }
    /// A `switch` of two cases whose index was read as a byte, compared in one register and jumped by another: its bound is
    /// lost (256), and the bytes behind its table are a function with a number in it that is a code address by accident.
    /// The table is the two entries relocations name; without relocations nothing says so
    #[test]
    fn a_table_ends_where_its_relocations_do() {
        let f = 0x40_1000u64;
        // movzx edx,byte [ecx]; mov [esp-4],edx; mov edi,[esp-4]; jmp [edi*4+0x401020]
        let mut text = hex("0fb611895424fc8b7c24fcff24bd20104000");
        text.resize(0x18, 0xcc);
        text.extend(hex("c3ccccccc3cccccc"));                                        // the cases, at 0x401018 and 0x40101c
        text.extend(0x40_1018u32.to_le_bytes()); text.extend(0x40_101cu32.to_le_bytes());
        text.extend(hex("558bec6890" /* push ebp; mov ebp,esp; push .. */)); text.resize(0x30, 0x90);
        text.extend(0x40_1005u32.to_le_bytes());                                     // the number: inside an instruction
        text.resize(0x440, 0x90);
        let targets = |relocs: Vec<u64>| { let (f, _, _) = decode_func(&image32(text.clone(), relocs), f, &BTreeSet::from([f])); (f.tables.values().next().cloned().unwrap_or_default().into_iter().collect::<BTreeSet<u64>>(), f.data) };
        let (cases, data) = targets(vec![f + 0xe, f + 0x20, f + 0x24]);
        assert_eq!(cases, BTreeSet::from([f + 0x18, f + 0x1c]));
        assert_eq!(data, vec![(f + 0x20, f + 0x28)]);
        assert!(targets(Vec::new()).0.contains(&(f + 5)));
        // relocations that do not name the table in the jump (a packer's few, a leftover of a fixed image) say nothing of it
        assert!(targets(vec![f + 0x400]).0.is_superset(&cases));
        // another function's table further on, which relocations name too, is no part of this one
        text[0x38..0x3c].copy_from_slice(&0x40_1030u32.to_le_bytes());
        let got = decode_func(&image32(text.clone(), vec![f + 0xe, f + 0x20, f + 0x24, f + 0x38]), f, &BTreeSet::from([f])).0;
        assert_eq!((got.tables[&(f + 0xb)].clone(), got.data), (vec![f + 0x18, f + 0x1c], vec![(f + 0x20, f + 0x28)]));
        // a 0 between two entries is a case that never comes: the table goes on
        text[0x28..0x2c].fill(0);
        text[0x2c..0x30].copy_from_slice(&0x40_101cu32.to_le_bytes());
        let got = decode_func(&image32(text, vec![f + 0xe, f + 0x20, f + 0x24, f + 0x2c]), f, &BTreeSet::from([f])).0;
        assert_eq!(got.data, vec![(f + 0x20, f + 0x30)]);
    }
    /// A `switch` over '0' to '9' that compares both bounds, by an index table behind its table: the lower bound is not
    /// known, so the index table seems to start in the function's own code. The function is read to its end
    #[test]
    fn an_index_table_that_seems_to_start_in_its_function() {
        let f = 0x40_1000u64;
        // push ebp; mov ebp,esp; mov eax,[ebp+8]; cmp eax,30h; jb D; cmp eax,39h; ja D; movzx ecx,byte [eax+(X-30h)]; jmp [ecx*4+T];
        // case: xor eax,eax; pop ebp; ret; nop*8; D: mov eax,1; pop ebp; ret; nop*6; T; X
        let mut text = hex("558bec8b450883f830722083f839771b0fb68810104000ff248d3810400033c05dc3");
        text.resize(0x2b, 0x90);
        text.extend(hex("b8010000005dc3")); text.resize(0x38, 0x90);
        text.extend(0x40_101eu32.to_le_bytes()); text.extend(0x40_102bu32.to_le_bytes());
        text.extend([0, 1, 0, 1, 0, 1, 0, 1, 0, 1]); text.resize(0x60, 0xcc);
        let got = decode_func(&image32(text, vec![f + 0x13, f + 0x1a, f + 0x38, f + 0x3c]), f, &BTreeSet::from([f])).0;
        assert!([0x10, 0x17, 0x1e, 0x20, 0x21, 0x2b].iter().all(|o| got.insns.contains_key(&(f + o))));
        assert!(got.tables[&(f + 0x17)].contains(&(f + 0x1e)) && !got.bad);
    }
    /// The function at `f` with its open jumps looked at (open_func), or as it was
    fn opened(img: &Image, f: u64) -> Func {
        let one = BTreeSet::from([f]);
        open_func(img, f, &one).unwrap_or_else(|| decode_func(img, f, &one)).0
    }
    /// A `switch` over 4 to 11 in a loop (Volgarr the Viking): what is compared is the value less 4, in another register, and
    /// the index table is read by the value itself. Every case is found, and no bytes are named as a table's
    #[test]
    fn an_index_table_read_by_the_register_before_the_compare() {
        let f = 0x40_1000u64;
        // xor edi,edi; L: lea edx,[edi-4]; cmp edx,7; ja D; movzx ecx,byte [edi+(X-4)]; jmp [ecx*4+T];
        // mov ecx,1; jmp N; mov ecx,2; jmp N; D: xor ecx,ecx; N: add edi,1; cmp edi,12; jl L; ret; T; X
        let mut text = hex("33ff8d57fc83fa07771c0fb68f48104000ff248d40104000b901000000eb09b902000000eb0233c983c70183ff0c7cd2c3");
        text.resize(0x40, 0xcc);
        for a in [0x40_1018u32, 0x40_101f, 0x40_1026] { text.extend(a.to_le_bytes()); }
        text.extend([0, 2, 1, 0, 2, 2, 1, 0]); text.resize(0x80, 0xcc);
        let got = opened(&image32(text, vec![f + 0xd, f + 0x14, f + 0x40, f + 0x44, f + 0x48]), f);
        assert_eq!(got.tables[&(f + 0x11)], vec![f + 0x18, f + 0x1f, f + 0x26]);
        assert!(got.data.is_empty() && got.insns.contains_key(&(f + 0x1f)));
    }
    /// A `switch` whose default never comes, by an index table right behind its table (Volgarr the Viking): nothing is compared.
    /// The table goes up to the index table; where an entry of it is no case, nothing is read
    #[test]
    fn a_table_that_goes_up_to_its_index_table() {
        let f = 0x40_1000u64;
        // movzx edx,byte [ecx+X]; jmp [edx*4+T]; xor eax,eax; ret; mov eax,1; ret; T; X
        let mut text = hex("0fb69128104000ff24952010400033c0c3b801000000c3");
        text.resize(0x20, 0xcc);
        text.extend(0x40_100eu32.to_le_bytes()); text.extend(0x40_1011u32.to_le_bytes());
        text.extend([0, 1, 1, 0, 1]); text.resize(0x40, 0xcc);
        let got = opened(&image32(text.clone(), Vec::new()), f);
        assert_eq!(got.tables[&(f + 7)], vec![f + 0xe, f + 0x11]);
        text[0x24..0x28].copy_from_slice(&0x40_1000u32.to_le_bytes());
        assert!(opened(&image32(text, Vec::new()), f).tables.is_empty());
    }
    /// A `switch` over 0 to 9 whose value comes two ways: on one a compare says something of the value less 1, in another
    /// register, on the other a call made it. The compare before the jump tells how long the table is, whatever the first
    /// compare says: values inside the table, some past its end, some below 0
    #[test]
    fn a_compare_on_one_way_in_takes_nothing_from_the_table() {
        let f = 0x40_1000u64;
        // lea edx,[ecx-1]; cmp edx,3 (cmp edx,11; lea edx,[ecx+1], cmp edx,3); jbe L; call G; mov ecx,eax; L: mov edx,ecx;
        // cmp ecx,9; mov ecx,[esp+8]; ja D; jmp [edx*4+T]; ten cases of one byte; D: ret; T; G: ret
        for first in ["8d51ff83fa03", "8d51ff83fa0b", "8d510183fa03"] {
            let mut text = hex(&format!("{first}7607e85300000089c189ca83f9098b4c24087711ff249530104000"));
            text.resize(0x2c, 0xc3); text.resize(0x30, 0xcc);
            for k in 0..10u32 { text.extend((0x40_1021 + k).to_le_bytes()); }
            text.resize(0x60, 0xcc); text.push(0xc3); text.resize(0x80, 0xcc);
            let img = image32(text, Vec::new());
            let got = decode_func(&img, f, &BTreeSet::from([f])).0;
            assert_eq!(got.tables[&(f + 0x1a)], (0..10).map(|k| f + 0x21 + k).collect::<Vec<_>>());
            assert!(open_func(&img, f, &BTreeSet::from([f])).is_none());
        }
    }
    /// The same with no compare before the jump: nothing says what the call made, and the jump stays open. With the call's
    /// way gone the compare holds on every way, and the four values it leaves are the table
    #[test]
    fn a_way_in_that_says_nothing_leaves_the_jump_open() {
        let f = 0x40_1000u64;
        // lea edx,[ecx-1]; cmp edx,3; jbe L; call G; mov ecx,eax (or: ret); L: jmp [ecx*4+T]; four cases; T-4: G: ret
        for (way, known) in [("e85300000089c1", false), ("c3cccccccccccc", true)] {
            let mut text = hex(&format!("8d51ff83fa037607{way}ff248d2c104000c3c3c3c3"));
            text.resize(0x30, 0xcc);
            for k in 0..4u32 { text.extend((0x40_1016 + k).to_le_bytes()); }
            text.resize(0x60, 0xcc); text.push(0xc3); text.resize(0x80, 0xcc);
            let got = opened(&image32(text, Vec::new()), f);
            let want = if known { Some((0x16..0x1a).map(|k| f + k).collect::<Vec<_>>()) } else { None };
            assert_eq!(got.tables.get(&(f + 0xf)).cloned(), want);
        }
    }
    /// A `switch` whose default never comes and whose lowest case is 4 (or 2): the instruction names the index table by a
    /// place 4 (or 2) bytes before it, inside the table. The table's last entry is read all the same
    #[test]
    fn a_table_whose_index_table_is_named_by_a_place_before_it() {
        let f = 0x40_1000u64;
        // movzx edx,byte [ecx+X-n]; jmp [edx*4+T]; xor eax,eax; ret; mov eax,1; ret; mov eax,2; ret; T; X
        let mut text = hex("0fb69128104000ff24952010400033c0c3b801000000c3b802000000c3");
        text.resize(0x20, 0xcc);
        for a in [0x40_100eu32, 0x40_1011, 0x40_1017] { text.extend(a.to_le_bytes()); }
        text.extend([0, 1, 2, 0, 2]); text.resize(0x40, 0xcc);
        for n in [0, 2, 4] {
            text[3..7].copy_from_slice(&(0x40_102cu32 - n).to_le_bytes());
            let got = opened(&image32(text.clone(), Vec::new()), f);
            assert_eq!(got.tables[&(f + 7)], vec![f + 0xe, f + 0x11, f + 0x17], "less {n}");
        }
    }
    /// A `switch` with no compare whose last case ends in a call that does not return, right before its table (a function
    /// only a pointer names; it is found, and it stays), and one whose index table ends where another function starts, with a
    /// first byte that could be an index. Both are opened, nothing is turned down, and no byte is named as a table's
    #[test]
    fn an_open_jump_takes_no_function_away() {
        let (base, n) = (0x40_1000u64, 0x100usize);
        let a32 = |t: &mut Vec<u8>, a: u64| t.extend((a as u32).to_le_bytes());
        // E: ret. F (0x20): movzx edx,byte [ecx+X]; jmp [edx*4+T]; mov eax,1; ret; push 7; call E; T: 2 entries; X: 0, 1, 1, 0
        let mut text = vec![0xc3]; text.resize(0x20, 0xcc);
        text.extend(hex("0fb691")); a32(&mut text, base + 0x44); text.extend(hex("ff2495")); a32(&mut text, base + 0x3c);
        text.extend(hex("b801000000c36a07e8")); a32(&mut text, (base + 0).wrapping_sub(base + 0x3b)); text.push(0x90);
        assert_eq!(text.len(), 0x3c);
        a32(&mut text, base + 0x2e); a32(&mut text, base + 0x34); text.extend([0, 1, 1, 0]); text.resize(0x60, 0xcc);
        // G (0x60): the same with 17 cases of one byte; its index table's 13 bytes end where H starts: movzx eax,byte [esp+4]; ret
        text.extend(hex("0fb691")); a32(&mut text, base + 0xc4); text.extend(hex("ff2495")); a32(&mut text, base + 0x80);
        text.resize(0x7f, 0xc3); text.push(0xcc);
        for k in 0..17 { a32(&mut text, base + 0x6e + k); }
        text.extend((0..12).map(|k| k as u8)); text.extend(hex("0fb6442404c3")); text.resize(n, 0xcc);
        let mut img = image32(text, Vec::new());
        let mut data = Vec::new(); for a in [0x20u64, 0x60, 0xd0] { a32(&mut data, base + a); }
        img.sections.push((base + 0x1000, data, 12)); img.raw.push(0x600); img.size = 0x3000; img.ranges = vec![(0x40_0000, 0x40_3000)];
        let found = discover32(&img, &BTreeSet::from([base]), &BTreeSet::new());
        assert_eq!(found.soft, BTreeSet::from([base + 0x20, base + 0x60, base + 0xd0]));
        assert_eq!(found.not_code + found.inside, 0);
        assert_eq!(found.funcs[&(base + 0x20)].tables[&(base + 0x27)], [base + 0x2e, base + 0x34]);
        assert_eq!(found.funcs[&(base + 0x60)].tables[&(base + 0x67)].len(), 17);
        assert!(found.funcs.values().all(|f| f.data.is_empty() && !f.bad));
    }
    /// An open jump whose new code does not hold: a case runs into bytes that are no instruction, calls what is no function, or
    /// starts inside another function's instruction. The function is left as it was, and its jump open
    #[test]
    fn an_open_jump_whose_code_does_not_hold_stays_open() {
        let base = 0x40_1000u64;
        // F (0x20): movzx edx,byte [ecx+X]; jmp [edx*4+T]; two cases; T; X. 0x60: bytes that are no instruction.
        // H (0x70), a direct call's target: mov eax,0xc3c3c3c3; ret
        let of = |second: &str, at: u64| {
            let mut text = hex("e86b000000c3"); text.resize(0x20, 0xcc);
            text.extend(hex("0fb69144104000ff24953c104000c3")); text.extend(hex(second)); text.resize(0x3c, 0xcc);
            for a in [base + 0x2e, at] { text.extend((a as u32).to_le_bytes()); }
            text.extend([0, 1, 1, 0]); text.resize(0x60, 0xcc); text.extend([0xff; 4]); text.resize(0x70, 0xcc);
            text.extend(hex("b8c3c3c3c3c3")); text.resize(0x80, 0xcc);
            let mut img = image32(text, Vec::new());
            img.sections.push((base + 0x1000, ((base + 0x20) as u32).to_le_bytes().to_vec(), 4)); img.raw.push(0x600); img.size = 0x3000; img.ranges = vec![(0x40_0000, 0x40_3000)];
            let found = discover32(&img, &BTreeSet::from([base]), &BTreeSet::new());
            assert_eq!((found.hard, found.soft, found.not_code + found.inside), (BTreeSet::from([base, base + 0x70]), BTreeSet::from([base + 0x20]), 0));
            let f = &found.funcs[&(base + 0x20)];
            assert!(!f.bad && f.data.is_empty());
            (f.tables.get(&(base + 0x27)).map_or(0, Vec::len), f.insns.len())
        };
        assert_eq!(of("c3", base + 0x2f), (2, 4));                      // both hold
        assert_eq!(of("eb2f", base + 0x2f), (0, 2));                    // jmp 0x60
        assert_eq!(of("e82c000000c3", base + 0x2f), (0, 2));            // call 0x60
        assert_eq!(of("eb42", base + 0x2f), (0, 2));                    // jmp 0x73, inside H's mov
    }
    /// Rust's `match` on an enum: a table of offsets from itself that no compare bounds, with a zero where the type has no
    /// such value. The zero is a hole and the first entry that leads out of the function ends the table: in a function
    /// with an exception-table entry, in a leaf without one, and where the table's base is copied from another register
    #[test]
    fn a_table_of_offsets_from_itself_that_nothing_bounds() {
        let f = 0x1_4000_1000u64;
        // lea rdx,[T]; movsxd rax,[rdx+rcx*4]; add rax,rdx; jmp rax; three cases: mov eax,n; ret
        // (copied: lea r10,[T]; mov rdx,r10 in place of the first)
        for (head, pdata) in [("488d15f9000000", true), ("488d15f9000000", false), ("4c8d15f90000004c89d2", true)] {
            let mut text = hex(head);
            text.extend(hex("4863048a4801d0ffe0"));
            let (jmp, first) = (f + text.len() as u64 - 2, f + text.len() as u64);
            text.extend(hex("b800000000c3b801000000c3b802000000c3"));
            let code = text.len() as u64;
            text.resize(0x100, 0xcc);
            let cases = [first, first + 6, first + 12];
            for e in [cases[0], f + 0x100, cases[1], cases[2]] { text.extend((e.wrapping_sub(f + 0x100) as u32).to_le_bytes()); }
            text.extend(0x7fff_fff0u32.to_le_bytes());   // (what lies behind the table)
            let n = text.len() as u64;
            let own = if pdata { BTreeMap::from([(f, f + code)]) } else { BTreeMap::new() };
            let img = image64(0x1_4000_0000, text, n, n, own, BTreeMap::new());
            let (func, _, _) = decode_func(&img, f, &BTreeSet::from([f]));
            let got: BTreeSet<u64> = func.tables.get(&jmp).unwrap_or_else(|| panic!("{head} {pdata}: no table")).iter().copied().collect();
            assert_eq!(got, BTreeSet::from(cases), "{head} {pdata}");
        }
    }
    /// A `switch` in a loop whose target is worked out before it and kept on the stack, in a slot that holds another
    /// register first: the jump through the slot has the table's targets
    #[test]
    fn a_table_whose_target_is_kept_on_the_stack() {
        let f = 0x1_4000_1000u64;
        // mov [rsp+30h],r14; lea rcx,[T]; movsxd rax,[rcx+rax*4]; add rax,rcx; mov [rsp+30h],rax; L: dec edx; js out; jmp [rsp+30h];
        // two cases: inc r8d; jmp L; out: ret
        let mut text = hex("4c897424");
        text.extend(hex("30488d0df400000048630481" /* T: 5+7+f4 = 100h */));
        text.extend(hex("4801c84889442430ffca780cff64243041ffc0ebf441ffc1ebefc3"));
        let code = text.len() as u64;
        let (jmp, a, b) = (f + 0x1c, f + 0x20, f + 0x25);
        text.resize(0x100, 0xcc);
        for e in [a, b] { text.extend((e.wrapping_sub(f + 0x100) as u32).to_le_bytes()); }
        text.extend(0x7fff_fff0u32.to_le_bytes());
        let n = text.len() as u64;
        let img = image64(0x1_4000_0000, text, n, n, BTreeMap::from([(f, f + code)]), BTreeMap::new());
        let (func, _, _) = decode_func(&img, f, &BTreeSet::from([f]));
        assert_eq!(func.tables.get(&jmp).map(|t| t.iter().copied().collect()), Some(BTreeSet::from([a, b])), "{:x?}", func.insns.keys());
    }
    /// A `mov` to or from memory with a DS prefix is an atomic one, in 64-bit code; the same bytes without it, a `mov`
    /// between registers and one with another segment are not
    #[test]
    fn a_marked_mov() {
        for (h, bits, marked) in [("3e488b01", 64, true), ("3e488901", 64, true), ("3ec60101", 64, true), ("488b01", 64, false), ("3e4889c8", 64, false), ("65488b01", 64, false), ("3e8b01", 32, false)] {
            let code = hex(h);
            assert_eq!(marked_mov(&Decoder::new(bits, &code, DecoderOptions::NONE).decode()), marked, "{h}");
        }
    }
    /// The same `switch` without an index table: what is read for its table starts in the function's code, where the jump's
    /// own address, which a relocation names, looks like an entry. The table's cases are found all the same
    #[test]
    fn a_table_read_from_before_its_jump() {
        let f = 0x40_1000u64;
        // push ebp; mov ebp,esp; push esi; mov eax,[ebp+8]; cmp eax,30h; jb D; cmp eax,39h; ja D; jmp [eax*4+T-0C0h]; D: pop esi; pop ebp; ret; nop*5
        let mut text = vec![0xcc; 0x100];
        text.extend(hex("558bec568b450883f830720c83f8397707ff2485801040005e5dc39090909090"));
        text.extend(hex("33c05e5dc3"));                                              // the case, at f+0x120
        text.resize(0x140, 0x90);
        for _ in 0..10 { text.extend(0x40_1120u32.to_le_bytes()); }
        text.resize(0x180, 0xcc);
        let relocs = [0x114].into_iter().chain((0..10).map(|k| 0x140 + 4 * k)).map(|o| f + o).collect();
        let got = decode_func(&image32(text, relocs), f + 0x100, &BTreeSet::from([f + 0x100])).0;
        assert!(got.tables[&(f + 0x111)].contains(&(f + 0x120)));
        assert!(got.insns.contains_key(&(f + 0x120)));
    }
    /// A `switch` whose default ends in a call that does not return, with alignment and the table right behind it (Visual
    /// C++'s assertions, libpng's errors): the function is read up to its table, and is no bad one
    #[test]
    fn a_table_right_after_a_call_that_does_not_return() {
        let f = 0x40_1000u64;
        // mov eax,[esp+4]; cmp eax,1; ja L; jmp [eax*4+T]; ret; ret; L: call g; mov edi,edi; nop*3; T; g: push ebp; mov ebp,esp; pop ebp; ret
        let mut text = hex("8b44240483f8017709ff24851c104000c3c3e80d0000008bff");
        text.resize(0x1c, 0x90);
        text.extend(hex("1010400011104000"));
        text.extend(hex("558bec5dc3"));
        let n = text.len() as u64;
        let mut img = image64(0x40_0000, text, n, n, BTreeMap::new(), BTreeMap::new());
        img.bits = 32;
        let (func, _, _) = decode_func(&img, f, &BTreeSet::from([f, f + 0x24]));
        assert_eq!(func.data, [(f + 0x1c, f + 0x24)]);
        assert_eq!(func.tables[&(f + 9)], [f + 0x10, f + 0x11]);
        assert!(func.insns.keys().all(|&a| a < f + 0x1c));
        assert!(!func.bad);
    }
    /// The same in an image with relocations, with bytes behind the table that are no instruction
    #[test]
    fn a_function_ends_at_its_own_table() {
        let f = 0x40_1000u64;
        // cmp eax,1; ja default (0x40100d); jmp [eax*4+0x401014]; ret; default: call 0x401040; mov edi,edi
        let mut text = hex("83f8017708ff248514104000c3e82e0000008bff");
        assert_eq!(text.len(), 0x14);
        text.extend(0x40_100cu32.to_le_bytes()); text.extend(0x40_100cu32.to_le_bytes());   // the table: `or al,10h; inc eax; ..`
        text.extend(hex("ffffffff"));                                                       // and what is no instruction
        text.resize(0x40, 0xcc); text.push(0xc3);
        let img = image32(text, vec![f + 8, f + 0x14, f + 0x18]);
        let (got, calls, _) = decode_func(&img, f, &BTreeSet::from([f]));
        assert!(!got.bad);
        assert_eq!(got.insns.keys().copied().collect::<Vec<u64>>(), [0, 3, 5, 0xc, 0xd, 0x12].map(|o| f + o));
        assert_eq!(calls, BTreeSet::from([f + 0x40]));
        assert!(decode_until(&img, f, &BTreeSet::from([f]), &BTreeSet::new()).0.bad, "without the table's start");
    }
    /// The same where the table's first bytes are no instruction (SteamWorld Dig): the decoder stops at the table's start
    #[test]
    fn a_function_ends_at_its_own_table_that_is_no_instruction() {
        let f = 0x40_1000u64;
        // cmp eax,1; ja default (0x40100d); jmp [eax*4+0x401014]; ret; default: call 0x401040; mov edi,edi
        let mut text = hex("83f8017708ff248514104000c3e82e0000008bff");
        text.extend(0x40_10feu32.to_le_bytes()); text.extend(0x40_10feu32.to_le_bytes());   // the table: `fe 10`, which is no instruction
        text.resize(0x40, 0xcc); text.push(0xc3); text.resize(0xfe, 0xcc); text.push(0xc3);
        let (got, _, _) = decode_func(&image32(text, vec![f + 8, f + 0x14, f + 0x18]), f, &BTreeSet::from([f]));
        assert!(!got.bad);
        assert_eq!(got.insns.keys().copied().collect::<Vec<u64>>(), [0, 3, 5, 0xd, 0x12, 0xfe].map(|o| f + o));
    }
    /// The UTF-16 text `./\` in a code section's data, with a function right behind it that only a pointer names
    /// (msvcr120.dll's `L"./\\"` and the destructor its bad_alloc is thrown with): the text's bytes decode, up to the
    /// middle of the function's first instruction, and the function is found all the same
    #[test]
    fn text_before_a_function_is_no_code() {
        let f = 0x40_1000u64;
        let mut text = hex("c3");                                                    // the entry: ret
        text.resize(0x10, 0xcc);
        text.extend(hex("2e002f005c000000" /* "./\\" */));
        text.extend(hex("c70130104000e9ddffffff" /* mov [ecx],0x401030; jmp 0x401000 */));
        text.resize(0x30, 0xcc);
        text.extend(0x40_1010u32.to_le_bytes()); text.extend(0x40_1018u32.to_le_bytes());
        text.resize(0x40, 0xcc);
        let img = image32(text, vec![f + 0x30, f + 0x34]);
        let found = discover32(&img, &BTreeSet::from([f]), &BTreeSet::new());
        assert!(found.soft.contains(&(f + 0x18)), "the function behind the text");
        assert!(!found.soft.contains(&(f + 0x10)), "the text");
    }
    /// The same text right behind a short function that ends in a call that does not return: the function is one
    #[test]
    fn a_function_right_before_a_text() {
        let f = 0x40_1000u64;
        let mut text = hex("c3");
        text.resize(0x10, 0xcc);
        text.extend(hex("6830104000e8e6ffffff" /* push 0x401030; call 0x401000 */));
        text.extend(hex("2e002f005c000000" /* L"./\\" */)); text.push(0xc3);
        text.resize(0x30, 0xcc);
        text.extend(0x40_1010u32.to_le_bytes());
        text.resize(0x40, 0xcc);
        let found = discover32(&image32(text, vec![f + 0x11, f + 0x30]), &BTreeSet::from([f]), &BTreeSet::new());
        assert!(found.soft.contains(&(f + 0x10)));
    }
    /// A hard function's table whose bound is lost is read as 256 entries, over the code behind it. A function in that code
    /// that a jump reaches and only a pointer in data names (0x401060) is found all the same: known code is no table
    #[test]
    fn a_table_read_too_long_hides_no_function() {
        let (base, f) = (0x40_0000u64, 0x40_1000u64);
        let mut text = hex("e81b000000e836000000c3");                                // call 0x401020; call 0x401040; ret
        text.resize(0x20, 0xcc);
        text.extend(hex("0fb6442404ff24852c104000"));                                // movzx eax,byte [esp+4]; jmp [eax*4+0x40102c]
        for _ in 0..3 { text.extend(0x40_1038u32.to_le_bytes()); }
        text.extend(hex("c3")); text.resize(0x40, 0xcc);
        text.extend(hex("31c0e919000000")); text.resize(0x60, 0xcc);                 // xor eax,eax; jmp 0x401060
        text.extend(hex("558bec5dc3")); text.resize(0x480, 0xcc);
        let n = text.len() as u64;
        let img = Image { bits: 32, base, entry: f, sections: vec![(f, text, n), (base + 0x2000, 0x40_1060u32.to_le_bytes().to_vec(), 4)], raw: vec![0x400, 0x1000], dirs: vec![(0, 0); 16], stack_reserve: 1 << 20,
            fixed: true, orig_base: base, text: vec![(f, f + n)], pdata: BTreeMap::new(), unwind: BTreeMap::new(), imports: Vec::new(),
            relocs: Vec::new(), size: 0x3000, is_dll: false, exports: Vec::new(), ranges: vec![(base, base + 0x3000)], elf: false, seeds: Vec::new(), moved: Vec::new(),
            jumps: BTreeMap::new(), ordered: BTreeSet::new(), ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false,
            dos_fixups: Vec::new(), dos_stack: 0 };
        let found = discover32(&img, &BTreeSet::from([f]), &BTreeSet::new());
        assert!(found.soft.contains(&(f + 0x60)), "soft: {:x?}", found.soft);
    }
    /// A 64-bit PE of one section, at RVA 0x1000: `text`, `n` bytes long, its code the first `text_end` of them
    fn image64(base: u64, text: Vec<u8>, n: u64, text_end: u64, pdata: BTreeMap<u64, u64>, unwind: BTreeMap<u64, u64>) -> Image {
        let f = base + 0x1000;
        Image { bits: 64, base, entry: f, sections: vec![(f, text, n)], raw: vec![0x400], dirs: vec![(0, 0); 16], stack_reserve: 1 << 20,
            fixed: false, orig_base: base, text: vec![(f, f + text_end)], pdata, unwind, imports: Vec::new(), relocs: Vec::new(), size: 0x2000,
            is_dll: false, exports: Vec::new(), ranges: vec![(base, base + 0x2000)], elf: false, seeds: Vec::new(),
            moved: Vec::new(), jumps: BTreeMap::new(), ordered: BTreeSet::new(), ps5: false, patched: BTreeSet::new(), reloc_values: Vec::new(), dos: false,
            dos_fixups: Vec::new(), dos_stack: 0 }
    }
    /// A function of two parts at RVA 0x1000, as MSVC splits one: `code` (at most 0x100 bytes), the first part up to
    /// 0x40 and the second, a chunk with an exception-table entry chained to the first's (UNW_FLAG_CHAININFO, LF5),
    /// from there to `end`; what follows it to `text_end` is data in the code section (a table). The table of the
    /// `jmp` at `jmp`, if the function has one
    fn two_part_table(base: u64, mut text: Vec<u8>, end: u64, text_end: u64, jmp: u64) -> Option<BTreeSet<u64>> {
        assert!(text.len() <= 0x100);
        text.resize(0x100, 0xcc);
        // the unwind information, at RVA 0x1100: the first part's (version 1, no codes), and at 0x1108 the chunk's,
        // chained to the first part's exception-table entry
        text.extend([1, 0, 0, 0, 0, 0, 0, 0, 0x21, 0, 0, 0]);
        for v in [0x1000u32, 0x1040, 0x1100] { text.extend(v.to_le_bytes()); }
        let n = text.len() as u64;
        let f = base + 0x1000;
        let img = image64(base, text, n, text_end, BTreeMap::from([(f, f + 0x40), (f + 0x40, f + end)]), BTreeMap::from([(f, base + 0x1100), (f + 0x40, base + 0x1108)]));
        let (func, _, _) = decode_func(&img, f, &BTreeSet::from([f]));
        func.tables.get(&(f + jmp)).map(|t| t.iter().copied().collect())
    }
    /// A switch in the second part of a function and its cases in the first (assembled from a file by hand). The
    /// first, `root`: `push rsi; mov esi,7; mov eax,[rcx]; test eax,eax; je chunk`, a second way into the chunk, and at
    /// 0x24 four cases, each `mov eax,N; pop rsi; ret`. The chunk, at 0x40: `test edx,edx; jne J; add eax,1; J: cmp
    /// eax,esi; ja default; lea r8,[base]; mov ecx,[r8+rax*4+T]; add rcx,r8; jmp rcx; default: xor eax,eax; pop rsi;
    /// ret`, and the table's eight entries after it. A ninth there names `default`: read by one who has no bound, as a table
    /// right behind its function says its own length (Metro Exodus), and not by one who has the constant for a bound.
    /// (Each test at a base of its own: what the lifter keeps, it keeps by address, and the tests run side by side)
    fn chunked_switch(base: u64, root: &str) -> Option<BTreeSet<u64>> {
        let mut text = hex(root);
        assert_eq!(text.len(), 0x40);
        text.extend(hex("85d2750383c00139f077144c8d05aeefffff418b8c80641000004c01c1ffe131c05ec3cc"));
        text.extend(hex("241000002b1000003210000039100000241000002b10000032100000391000005f100000"));   // at RVA 0x1064
        two_part_table(base, text, 0x63, 0x64, 0x5d)
    }
    /// The bound in a register the function keeps a constant in, as in Rise of the Tomb Raider's bit reader
    /// (0x140bcc900): ESI is 7 at the entry, another path writes it otherwise and sets 7 again before it joins
    /// (`or esi,-1; shl esi,cl; mov [rdx],esi; mov esi,7; jmp chunk`). The compare is after a join in the chunk, where
    /// no single path leads back to a `mov`, and the cases are in the other part: the switch was left unresolved
    #[test]
    fn a_table_bounded_by_a_register_the_function_keeps_a_constant_in() {
        let base = 0x1_4100_0000;
        let f = base + 0x1000;
        assert_eq!(chunked_switch(base, "56be070000008b0185c0743483ceffd3e68932be07000000eb26ccccccccccccccccccccb80a0000005ec3b80b0000005ec3b80c0000005ec3b80d0000005ec3"),
            Some(BTreeSet::from([f + 0x24, f + 0x2b, f + 0x32, f + 0x39])));
    }
    /// The same, but the other path reaches the chunk with what `or esi,-1; shl esi,cl` left: no bound
    #[test]
    fn a_kept_register_another_path_changes_bounds_nothing() {
        let base = 0x1_4200_0000;
        let f = base + 0x1000;
        assert_eq!(chunked_switch(base, "56be070000008b0185c0743483ceffd3e68932eb2bccccccccccccccccccccccccccccccb80a0000005ec3b80b0000005ec3b80c0000005ec3b80d0000005ec3"),
            Some(BTreeSet::from([f + 0x24, f + 0x2b, f + 0x32, f + 0x39, f + 0x5f])));
    }
    /// The same, but the other path sets ESI to 9: two constants, no bound
    #[test]
    fn a_kept_register_with_two_constants_bounds_nothing() {
        let base = 0x1_4300_0000;
        let f = base + 0x1000;
        assert_eq!(chunked_switch(base, "56be070000008b0185c07434be09000000eb2dccccccccccccccccccccccccccccccccccb80a0000005ec3b80b0000005ec3b80c0000005ec3b80d0000005ec3"),
            Some(BTreeSet::from([f + 0x24, f + 0x2b, f + 0x32, f + 0x39, f + 0x5f])));
    }
    /// A table indexed by `and eax,0xf`, two of whose 16 entries go to the function's default in a chained chunk (MSVC
    /// moves a switch's rare cases, often its default, into one; Rise of the Tomb Raider's 0x14039d09b). A bound the
    /// index's type gives is read while the entries are code of the function, which is its chunks too: the read
    /// stopped at the second entry in the chunk, and the case only the entries after it name was not lifted. The
    /// first part: `push rsi; mov eax,[rcx]; and eax,0xf; lea r8,[base]; mov ecx,[r8+rax*4+T]; add rcx,r8; jmp rcx`
    /// and five cases `mov eax,N; pop rsi; ret`. The chunk, at 0x40: `mov eax,-1; pop rsi; ret`; then the table
    #[test]
    fn a_table_read_into_a_chained_chunk_of_its_function() {
        let base = 0x1_4400_0000;
        let f = base + 0x1000;
        let mut text = hex("568b0183e00f4c8d05f3efffff418b8c80481000004c01c1ffe1b8010000005ec3b8020000005ec3b8030000005ec3b8040000005ec3b8050000005ec3cccccc");
        text.extend(hex("b8ffffffff5ec3cc"));
        // dflt, c1, c2, c3, c4, c1, c2, c3, c4, dflt, c5, c1, c2, c3, c4, c5
        text.extend(hex("401000001a10000021100000281000002f1000001a10000021100000281000002f10000040100000361000001a10000021100000281000002f10000036100000"));
        let cases: BTreeSet<u64> = [0x40u64, 0x1a, 0x21, 0x28, 0x2f, 0x36].iter().map(|o| f + o).collect();
        assert_eq!(two_part_table(base, text, 0x47, 0x48, 0x18), Some(cases));
    }
    /// A function of one part at RVA 0x1000, `code` up to 0x40, with a table of RVAs behind it and `int3` after that
    fn table_behind(base: u64, code: &str, table: &[u32], jmp: u64) -> Option<BTreeSet<u64>> {
        let mut text = hex(code);
        let end = text.len() as u64;
        text.resize(0x40, 0xcc);
        for v in table { text.extend(v.to_le_bytes()); }
        text.resize(0x100, 0xcc);
        let f = base + 0x1000;
        let img = image64(base, text, 0x100, 0x100, BTreeMap::from([(f, f + end)]), BTreeMap::new());
        let (func, _, _) = decode_func(&img, f, &BTreeSet::from([f]));
        func.tables.get(&(f + jmp)).map(|t| t.iter().map(|a| a - f).collect())
    }
    /// Into a DLL that was moved, only a relocated immediate is a pointer: `push` of a function's address, and of a
    /// number in the same range
    #[test]
    fn an_immediate_that_was_not_relocated_is_no_pointer_into_a_moved_dll() {
        let f = 0x40_1000u64;
        let mut text = hex("6820104000680c104000c3");   // push 0x401020; push 0x40100c; ret
        text.resize(0x20, 0xcc); text.push(0xc3);
        let mut img = image32(text, vec![f + 1]);
        let pushed = |img: &Image| decode_func(img, f, &BTreeSet::from([f])).2;
        assert_eq!(pushed(&img), BTreeSet::from([f + 0x0c, f + 0x20]), "a DLL that stays where it was linked");
        img.moved = vec![(img.base, img.base + img.size)];
        assert_eq!(pushed(&img), BTreeSet::from([f + 0x20]));
    }
    /// The same for the words of a data section, as in SDL2.dll: a function that only a pointer names, and a number
    /// that is the address one byte before it, where the last 0 of the padding reads over its first two instructions
    #[test]
    fn a_number_in_data_does_not_hide_a_function_of_a_moved_dll() {
        let f = 0x40_1000u64;
        let mut text = hex("c3"); text.resize(0x19, 0xcc);
        // lea esi,[esi+0]; then the function: push edi; push esi; mov eax,5; pop esi; pop edi; ret
        text.extend(hex("8db426000000005756b8050000005e5fc3"));
        let mut img = image32(text, vec![f + 0x800]);
        let data: Vec<u8> = [0x40_1020u32, 0x40_101f].iter().flat_map(|v| v.to_le_bytes()).collect();
        img.sections.push((f + 0x800, data, 8));
        let soft = |img: &Image| discover32(img, &BTreeSet::from([f]), &BTreeSet::new()).soft;
        assert_eq!(soft(&img), BTreeSet::from([f + 0x1f]), "a DLL that stays where it was linked");
        img.moved = vec![(img.base, img.base + img.size)];
        assert_eq!(soft(&img), BTreeSet::from([f + 0x20]));
    }
    /// Functions 16 bytes apart spread over the files about evenly: 160,000 of them over 160 files, 1,000 each on average
    #[test]
    fn functions_spread_over_the_files_by_address() {
        let mut files = [0usize; 160];
        for k in 0..160_000u64 { files[file_of(0x1_4000_1000 + 16 * k, 0, 160)] += 1; }
        assert!(files.iter().all(|&n| n > 850 && n < 1150), "{files:?}");
        assert_ne!(file_of(0x1_4000_1000, 0, 160), file_of(0x1_4000_1000, 1, 160));   // (a large function's pieces go apart)
    }
    /// A case the source says never comes is an entry of 0 in MSVC's table: `movzx eax,byte [rcx]; lea r8,[base]; mov
    /// ecx,[r8+rax*4+T]; add rcx,r8; jmp rcx`, and three cases. The entries after the hole are the table's too
    #[test]
    fn a_table_with_a_hole() {
        let code = "0fb6014c8d05f6efffff418b8c80401000004c01c1ffe1b80a000000c3b80b000000c3b80c000000c3";
        assert_eq!(table_behind(0x1_4600_0000, code, &[0x1017, 0, 0x101d, 0x1023, 0x101d], 0x15), Some(BTreeSet::from([0x17, 0x1d, 0x23])));
    }
    /// A table whose case comes from the stack, after `and eax,0x3f` of another value: `mov eax,edx; and eax,0x3f; mov
    /// [rsp+0x10],eax; mov eax,[rsp+8]; lea r8,[base]; mov ecx,[r8+rax*4+T]; add rcx,r8; jmp rcx`. Read up to the padding
    /// after its three entries; with an entry outside the function before the padding it is no table
    #[test]
    fn a_table_that_ends_at_the_padding_after_it() {
        let code = "89d083e03f894424108b4424084c8d05ecefffff418b8c80401000004c01c1ffe1b80a000000c3b80b000000c3b80c000000c3";
        assert_eq!(table_behind(0x1_4700_0000, code, &[0x1021, 0x1027, 0x102d], 0x1f), Some(BTreeSet::from([0x21, 0x27, 0x2d])));
        assert_eq!(table_behind(0x1_4800_0000, code, &[0x1021, 0x1027, 0x1050], 0x1f), None);
    }
    /// A loop that waits for another thread by reading memory takes REREAD (fixtures/polls runs such loops): the offsets
    /// poll_loops gives for a function of these bytes
    #[test]
    fn a_loop_that_only_reads_memory_reads_it_again() {
        let polls = |code: &str| {
            let base = 0x1_4500_0000;
            let (text, f) = (hex(code), base + 0x1000);
            let n = text.len() as u64;
            let img = image64(base, text, n, n, BTreeMap::from([(f, f + n)]), BTreeMap::new());
            poll_loops(&decode_func(&img, f, &BTreeSet::from([f])).0, f).into_iter().map(|a| a - f).collect::<Vec<_>>()
        };
        assert_eq!(polls("4831c0488b014839f074f8c3"), [3]);           // xor rax,rax; L: mov rax,[rcx]; cmp rax,rsi; je L
        assert_eq!(polls("488b01f3904839f074f6c3"), [0]);             // with a pause
        assert_eq!(polls("f3904839310f84f5ffffffc3"), [0]);           // L: pause; cmp [rcx],rsi; je L (a near jump)
        assert_eq!(polls("8a0148ffc184c075f7c3"), []);                // a string's end looked for: a new address each round
        assert_eq!(polls("488b014889024839f074f5c3"), []); // it writes memory too
        assert_eq!(polls("488b01e8050000004839f074f3c3c3"), []);      // it calls
        // each round the same: at any length (here 17 instructions)
        assert_eq!(polls(&format!("488b01{}4839f074eac3", "90".repeat(14))), [0]);
        // rounds counted, `L: mov rax,[rcx]; inc rdx; (nops); cmp rax,rsi; je L`: up to 16 instructions
        let counts = |n: usize| format!("488b0148ffc2{}4839f074{:02x}c3", "90".repeat(n), 0xf5 - n);
        assert_eq!(polls(&counts(12)), [0]);
        assert_eq!(polls(&counts(13)), []);
        // a jump back into code that does not come back to it (`jmp f; g: jmp out; f: mov rax,[rcx]; jmp g; out: ret`)
        assert_eq!(polls("eb03eb0690488b01ebf8c3"), []);
    }
    /// A 64-bit image with its bytes at RVA 0x1000, code up to 0x1080, and tables after it: 32-bit values at the RVAs given
    fn image_with_tables(base: u64, code: &[(u64, &str)], tables: &[(u64, &[u32])], pdata: &[(u64, u64)], unwind: &[(u64, u64)]) -> Image {
        let mut text = vec![0xccu8; 0x200];
        let mut put = |rva: u64, b: &[u8]| text[(rva - 0x1000) as usize..][..b.len()].copy_from_slice(b);
        for (rva, h) in code { put(*rva, &hex(h)); }
        for (rva, v) in tables { put(*rva, &v.iter().flat_map(|x| x.to_le_bytes()).collect::<Vec<u8>>()); }
        let at = |v: &[(u64, u64)]| v.iter().map(|&(a, b)| (base + a, base + b)).collect::<BTreeMap<u64, u64>>();
        image64(base, text, 0x200, 0x80, at(pdata), at(unwind))
    }
    /// C++ exceptions of an image with Visual C++'s runtime linked into it (/MT), by an incremental link: the handler at 0x1020 has
    /// no name, and the tables name the funclets through `jmp rel32` (GOG's Galaxy64.dll). The function at 0x1000 has a catch
    /// (0x1040, by 0x1030) that goes on at 0x1008, and a destructor (0x1050, by 0x1038). Without FH3's magic number it has neither
    #[test]
    fn exceptions_of_a_runtime_linked_into_the_image() {
        let of = |magic: u32| {
            let base = 0x1_4900_0000u64;
            let img = image_with_tables(base, &[(0x1000, "90909090909090909090909090909090c3"), (0x1020, "c3"), (0x1030, "e90b000000"), (0x1038, "e913000000"), (0x1040, "488d05c1ffffffc3"), (0x1050, "c3")],
                &[(0x1080, &[0x19, 0x1020, 0x1090]), (0x1090, &[magic, 2, 0x10c0, 1, 0x10d0, 0, 0]), (0x10c0, &[u32::MAX, 0x1038, u32::MAX, 0]), (0x10d0, &[0, 0, 1, 1, 0x10e4]), (0x10e4, &[0, 0, 0, 0x1030, 0])],
                &[(0x1000, 0x1011), (0x1040, 0x1048), (0x1050, 0x1051)], &[(0x1000, 0x1080)]);
            let rva = |v: Vec<u64>| v.into_iter().map(|a| a - base).collect::<BTreeSet<u64>>();
            (rva(landing_pads(&img, base + 0x1000)), rva(msvc_funclets(&img, base + 0x1000)))
        };
        assert_eq!(of(0x1993_0522), (BTreeSet::from([0x1008]), BTreeSet::from([0x1030, 0x1038])));
        assert_eq!(of(0x1234_5678), (BTreeSet::new(), BTreeSet::new()));
    }
    /// __C_specific_handler linked into the image: its scope table is known by its contents. The function at 0x1000 has an __except
    /// block at 0x100c for "always" and one at 0x100e with a filter at 0x1050. A scope outside the function makes it no scope table
    #[test]
    fn a_scope_table_whose_handler_has_no_name() {
        let of = |end: u32| {
            let base = 0x1_4a00_0000u64;
            let img = image_with_tables(base, &[(0x1000, "90909090909090909090909090909090c3"), (0x1020, "c3"), (0x1050, "c3")],
                &[(0x1080, &[0x09, 0x1020, 2, 0x1000, 0x1004, 1, 0x100c, 0x1004, end, 0x1050, 0x100e])], &[(0x1000, 0x1011), (0x1050, 0x1051)], &[(0x1000, 0x1080)]);
            (landing_pads(&img, base + 0x1000).iter().map(|a| a - base).collect::<Vec<_>>(), msvc_funclets(&img, base + 0x1000).iter().map(|a| a - base).collect::<Vec<_>>())
        };
        assert_eq!(of(0x1008), (vec![0x100c, 0x100e], vec![0x1050]));
        assert_eq!(of(0x1018), (vec![], vec![]));
    }
    /// A throw through a _CxxThrowException linked into the image: `lea rdx,[ThrowInfo]; call`. The thrown type's destructor (0x1050)
    /// and copy constructor (0x1058) are functions, as the ThrowInfo's own contents say what it is: a type's name begins with a dot
    #[test]
    fn a_throw_whose_function_has_no_name() {
        let of = |name: &str| {
            let base = 0x1_4b00_0000u64;
            let img = image_with_tables(base, &[(0x1000, "488d1579000000e814000000cc"), (0x1020, "c3"), (0x1050, "c3"), (0x1058, "c3")],
                &[(0x1080, &[0, 0x1050, 0, 0x1090]), (0x1090, &[1, 0x1098]), (0x1098, &[0, 0x10c0, 0, u32::MAX, 0, 8, 0x1058]), (0x10d0, &[u32::from_le_bytes(name.as_bytes().try_into().unwrap())])],
                &[(0x1000, 0x100d)], &[]);
            let f = base + 0x1000;
            decode_func(&img, f, &BTreeSet::from([f])).1.into_iter().map(|a| a - base).collect::<BTreeSet<u64>>()
        };
        assert_eq!(of(".?AV"), BTreeSet::from([0x1020, 0x1050, 0x1058]));
        assert_eq!(of("none"), BTreeSet::from([0x1020]));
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
