// SPDX-License-Identifier: GPL-2.0-or-later
//! An Atari 2600 cartridge: the 6507's code (a 6502 with 13 address lines) lifted to C, for the runtime of
//! rt/atari-2600/. A cartridge has no header: tools/build-app.sh says which platform it is (`--platform atari-2600`).
//!
//! The cartridge is cut into 1 KB units, and the machine sees four 1 KB windows (slots) at 0x1000-0x1FFF, each showing
//! one unit; bank switching changes which (the scheme: none for 2 KB and 4 KB, Atari's F8 for 8 KB, or Parker
//! Brothers' E0, whose last window always shows the last unit). Every unit is lifted once for each window it can be
//! seen in, and at every byte (a superset of the code: whatever entry the game takes, it is lifted; what is data
//! is lifted too, and never run). One C function per (unit, window) holds a label per byte; a jump within the same
//! window is a goto, any other transfer sets the program counter and returns to the runtime's dispatcher, which
//! calls the function of the unit the window shows now.
//!
//! The lifted code counts cycles (`a26.cyc`), as the TIA needs: each instruction adds its own before its memory access
//! (which happens on its last cycle, or on the third-last for a read-modify-write), the rest after, and the extra
//! cycle of an indexed access that crosses a page, or of a branch taken, when it happens.
use std::fmt::Write as _;

#[derive(Clone, Copy, PartialEq, Debug)]
enum Mode { Imp, Acc, Imm, Zp, Zpx, Zpy, Abs, Abx, Aby, Ind, Izx, Izy, Rel }

/// A cartridge's bank-switching scheme (rt/atari-2600/atari.h says the same numbers)
#[derive(Clone, Copy, PartialEq)]
pub enum Scheme { K2 = 0, K4 = 1, F8 = 2, E0 = 3 }

fn size(m: Mode) -> u16 {
    match m { Mode::Imp | Mode::Acc => 1, Mode::Imm | Mode::Zp | Mode::Zpx | Mode::Zpy | Mode::Izx | Mode::Izy | Mode::Rel => 2, _ => 3 }
}

/// (mnemonic, mode, cycles, +1 when an indexed read crosses a page): the documented opcodes and the undocumented
/// ones games use; None for the rest (KIL and the unstable ones), which stop the app if they are reached
fn op(o: u8) -> Option<(&'static str, Mode, u8, bool)> {
    use Mode::*;
    // the eight-mode groups (ORA AND EOR ADC STA LDA CMP SBC) share their layout
    let alu = |m: &'static str, o: u8| -> Option<(&'static str, Mode, u8, bool)> {
        Some(match o & 0x1F { 0x09 => (m, Imm, 2, false), 0x05 => (m, Zp, 3, false), 0x15 => (m, Zpx, 4, false), 0x0D => (m, Abs, 4, false),
            0x1D => (m, Abx, 4, true), 0x19 => (m, Aby, 4, true), 0x01 => (m, Izx, 6, false), 0x11 => (m, Izy, 5, true), _ => return None })
    };
    let rmw = |m: &'static str, o: u8| -> Option<(&'static str, Mode, u8, bool)> {
        Some(match o & 0x1F { 0x0A => (m, Acc, 2, false), 0x06 => (m, Zp, 5, false), 0x16 => (m, Zpx, 6, false), 0x0E => (m, Abs, 6, false), 0x1E => (m, Abx, 7, false), _ => return None })
    };
    // the undocumented read-modify-write-then-ALU group (SLO RLA SRE RRA DCP ISB)
    let urmw = |m: &'static str, o: u8| -> Option<(&'static str, Mode, u8, bool)> {
        Some(match o & 0x1F { 0x07 => (m, Zp, 5, false), 0x17 => (m, Zpx, 6, false), 0x0F => (m, Abs, 6, false), 0x1F => (m, Abx, 7, false),
            0x1B => (m, Aby, 7, false), 0x03 => (m, Izx, 8, false), 0x13 => (m, Izy, 8, false), _ => return None })
    };
    Some(match o {
        0x00 => ("BRK", Imp, 7, false), 0x20 => ("JSR", Abs, 6, false), 0x40 => ("RTI", Imp, 6, false), 0x60 => ("RTS", Imp, 6, false),
        0x4C => ("JMP", Abs, 3, false), 0x6C => ("JMP", Ind, 5, false),
        0x10 => ("BPL", Rel, 2, false), 0x30 => ("BMI", Rel, 2, false), 0x50 => ("BVC", Rel, 2, false), 0x70 => ("BVS", Rel, 2, false),
        0x90 => ("BCC", Rel, 2, false), 0xB0 => ("BCS", Rel, 2, false), 0xD0 => ("BNE", Rel, 2, false), 0xF0 => ("BEQ", Rel, 2, false),
        0x08 => ("PHP", Imp, 3, false), 0x28 => ("PLP", Imp, 4, false), 0x48 => ("PHA", Imp, 3, false), 0x68 => ("PLA", Imp, 4, false),
        0x18 => ("CLC", Imp, 2, false), 0x38 => ("SEC", Imp, 2, false), 0x58 => ("CLI", Imp, 2, false), 0x78 => ("SEI", Imp, 2, false),
        0xB8 => ("CLV", Imp, 2, false), 0xD8 => ("CLD", Imp, 2, false), 0xF8 => ("SED", Imp, 2, false),
        0x88 => ("DEY", Imp, 2, false), 0xCA => ("DEX", Imp, 2, false), 0xC8 => ("INY", Imp, 2, false), 0xE8 => ("INX", Imp, 2, false),
        0xAA => ("TAX", Imp, 2, false), 0xA8 => ("TAY", Imp, 2, false), 0xBA => ("TSX", Imp, 2, false), 0x8A => ("TXA", Imp, 2, false),
        0x9A => ("TXS", Imp, 2, false), 0x98 => ("TYA", Imp, 2, false), 0xEA => ("NOP", Imp, 2, false),
        0x24 => ("BIT", Zp, 3, false), 0x2C => ("BIT", Abs, 4, false),
        0xE0 => ("CPX", Imm, 2, false), 0xE4 => ("CPX", Zp, 3, false), 0xEC => ("CPX", Abs, 4, false),
        0xC0 => ("CPY", Imm, 2, false), 0xC4 => ("CPY", Zp, 3, false), 0xCC => ("CPY", Abs, 4, false),
        0xA2 => ("LDX", Imm, 2, false), 0xA6 => ("LDX", Zp, 3, false), 0xB6 => ("LDX", Zpy, 4, false), 0xAE => ("LDX", Abs, 4, false), 0xBE => ("LDX", Aby, 4, true),
        0xA0 => ("LDY", Imm, 2, false), 0xA4 => ("LDY", Zp, 3, false), 0xB4 => ("LDY", Zpx, 4, false), 0xAC => ("LDY", Abs, 4, false), 0xBC => ("LDY", Abx, 4, true),
        0x86 => ("STX", Zp, 3, false), 0x96 => ("STX", Zpy, 4, false), 0x8E => ("STX", Abs, 4, false),
        0x84 => ("STY", Zp, 3, false), 0x94 => ("STY", Zpx, 4, false), 0x8C => ("STY", Abs, 4, false),
        0x85 => ("STA", Zp, 3, false), 0x95 => ("STA", Zpx, 4, false), 0x8D => ("STA", Abs, 4, false), 0x9D => ("STA", Abx, 5, false),
        0x99 => ("STA", Aby, 5, false), 0x81 => ("STA", Izx, 6, false), 0x91 => ("STA", Izy, 6, false),
        0xC6 => ("DEC", Zp, 5, false), 0xD6 => ("DEC", Zpx, 6, false), 0xCE => ("DEC", Abs, 6, false), 0xDE => ("DEC", Abx, 7, false),
        0xE6 => ("INC", Zp, 5, false), 0xF6 => ("INC", Zpx, 6, false), 0xEE => ("INC", Abs, 6, false), 0xFE => ("INC", Abx, 7, false),
        // undocumented
        0x1A | 0x3A | 0x5A | 0x7A | 0xDA | 0xFA => ("NOP", Imp, 2, false),
        0x80 | 0x82 | 0x89 | 0xC2 | 0xE2 => ("NOP", Imm, 2, false),
        0x04 | 0x44 | 0x64 => ("NOP", Zp, 3, false),
        0x14 | 0x34 | 0x54 | 0x74 | 0xD4 | 0xF4 => ("NOP", Zpx, 4, false),
        0x0C => ("NOP", Abs, 4, false),
        0x1C | 0x3C | 0x5C | 0x7C | 0xDC | 0xFC => ("NOP", Abx, 4, true),
        0xA7 => ("LAX", Zp, 3, false), 0xB7 => ("LAX", Zpy, 4, false), 0xAF => ("LAX", Abs, 4, false), 0xBF => ("LAX", Aby, 4, true),
        0xA3 => ("LAX", Izx, 6, false), 0xB3 => ("LAX", Izy, 5, true),
        0x87 => ("SAX", Zp, 3, false), 0x97 => ("SAX", Zpy, 4, false), 0x8F => ("SAX", Abs, 4, false), 0x83 => ("SAX", Izx, 6, false),
        0x0B | 0x2B => ("ANC", Imm, 2, false), 0x4B => ("ALR", Imm, 2, false), 0x6B => ("ARR", Imm, 2, false),
        0xCB => ("SBX", Imm, 2, false), 0xEB => ("SBC", Imm, 2, false),
        _ => {
            let r = match o & 0xE0 { 0x00 => alu("ORA", o), 0x20 => alu("AND", o), 0x40 => alu("EOR", o), 0x60 => alu("ADC", o),
                0xA0 => alu("LDA", o), 0xC0 => alu("CMP", o), 0xE0 => alu("SBC", o), _ => None };
            if r.is_some() { return r; }
            let r = match o & 0xE0 { 0x00 => rmw("ASL", o), 0x20 => rmw("ROL", o), 0x40 => rmw("LSR", o), 0x60 => rmw("ROR", o), _ => None };
            if r.is_some() { return r; }
            return match o & 0xE0 { 0x00 => urmw("SLO", o), 0x20 => urmw("RLA", o), 0x40 => urmw("SRE", o), 0x60 => urmw("RRA", o),
                0xC0 => urmw("DCP", o), 0xE0 => urmw("ISB", o), _ => None };
        }
    })
}

/// The scheme of a cartridge, from its size; an 8 KB one is E0 when its code writes or reads E0's switches the way
/// Parker Brothers' games do (Stella's test), else F8
pub fn scheme_of(rom: &[u8]) -> Result<Scheme, String> {
    match rom.len() {
        2048 => Ok(Scheme::K2),
        4096 => Ok(Scheme::K4),
        8192 => {
            const E0: [[u8; 3]; 8] = [[0x8D, 0xE0, 0x1F], [0x8D, 0xE0, 0x5F], [0x8D, 0xE9, 0xFF], [0x0C, 0xE0, 0x1F],
                [0xAD, 0xE0, 0x1F], [0xAD, 0xE9, 0xFF], [0xAD, 0xED, 0xFF], [0xAD, 0xF3, 0xBF]];
            Ok(if E0.iter().any(|s| rom.windows(3).any(|w| w == s)) { Scheme::E0 } else { Scheme::F8 })
        }
        n => Err(format!("a cartridge of {n} bytes: 2 KB, 4 KB and 8 KB ones are read")),
    }
}

/// The windows (0..4) each 1 KB unit can be seen in
fn slots_of(scheme: Scheme, units: usize) -> Vec<Vec<usize>> {
    (0..units).map(|u| match scheme {
        Scheme::K2 => vec![u, u + 2],
        Scheme::K4 => vec![u],
        Scheme::F8 => vec![u % 4],
        Scheme::E0 => if u == 7 { vec![0, 1, 2, 3] } else { vec![0, 1, 2] },
    }).collect()
}

/// Whether a window's unit can change while code in it runs
fn switchable(scheme: Scheme, slot: usize) -> bool {
    match scheme { Scheme::K2 | Scheme::K4 => false, Scheme::F8 => true, Scheme::E0 => slot < 3 }
}

/// Whether an access to `a` (a cartridge address) can switch a bank
fn hotspot(scheme: Scheme, a: u16) -> bool {
    let a = a & 0x1FFF;
    match scheme { Scheme::K2 | Scheme::K4 => false, Scheme::F8 => a == 0x1FF8 || a == 0x1FF9, Scheme::E0 => (0x1FE0..=0x1FF7).contains(&a) }
}

/// Lifts the cartridge `rom` into `out` (app.c) and writes app.env beside it
pub fn lift(rom_path: &std::path::Path, out: &std::path::Path) -> Result<(), String> {
    let rom = std::fs::read(rom_path).map_err(|e| format!("{}: {e}", rom_path.display()))?;
    let scheme = scheme_of(&rom)?;
    lift_units(&rom, rom_path, out, scheme, false)
}

/// Lifts an Atari 800XL cartridge: 16 KB at 0x8000-0xBFFF (Atari's standard one), for rt/atari-800xl/. The same 6502,
/// with the 800XL's own names (a8 for a26) and an interrupt looked for before each instruction (atari800xl.rs)
pub fn lift_800xl(rom_path: &std::path::Path, out: &std::path::Path) -> Result<(), String> {
    let rom = std::fs::read(rom_path).map_err(|e| format!("{}: {e}", rom_path.display()))?;
    if rom.len() != 16384 { return Err(format!("an 800XL cartridge of {} bytes: the standard 16 KB one is read", rom.len())); }
    lift_units(&rom, rom_path, out, Scheme::K4, true)
}

fn lift_units(rom: &[u8], rom_path: &std::path::Path, out: &std::path::Path, scheme: Scheme, m800: bool) -> Result<(), String> {
    let units = rom.len() / 1024;
    let name = rom_path.file_name().unwrap().to_string_lossy().into_owned();
    let what = if m800 { "an 800XL cartridge".to_string() } else { format!("scheme {}", ["2K", "4K", "F8", "E0"][scheme as usize]) };
    let head = format!("// lifted from {name} ({} bytes, {what}) by crates/lifter/src/atari2600.rs\n#include \"{}\"\n", rom.len(), if m800 { "atari-800xl/a8.h" } else { "atari-2600/atari.h" });
    // the 800XL's names: what the 2600's code calls a26 is a8 there
    let names = |t: String| if m800 { t.replace("a26.", "a8.").replace("a26_", "a8_") } else { t };
    // each (unit, window) function in a file of its own (app_<n>.c), compiled in parallel and each with little memory;
    // app.c has the table of them and what the core looks for. Files of an earlier lift that this one does not
    // write are removed (tools/build-app.sh compiles every app*.c)
    let dir = out.parent().filter(|d| !d.as_os_str().is_empty()).unwrap_or(std::path::Path::new("."));
    for e in std::fs::read_dir(dir).map_err(|e| e.to_string())?.flatten() {
        let n = e.file_name().to_string_lossy().into_owned();
        if n.starts_with("app_") && (n.ends_with(".c") || n.ends_with(".c.o")) { let _ = std::fs::remove_file(e.path()); }
    }
    let mut c = head.clone();
    let mut table = vec![vec![None; 4]; units];
    let (mut lifted, mut traps, mut files) = (0usize, 0usize, 0usize);
    let slots = if m800 { (0..units).map(|_| vec![0]).collect() } else { slots_of(scheme, units) };
    for (u, slots) in slots.iter().enumerate() {
        for &s in slots {
            let f = format!("u{u}s{s}");
            let mut body = head.clone();
            let (l, t) = function(&mut body, &f, rom, u, s, scheme, m800);
            let body = names(body);
            lifted += l; traps += t; files += 1;
            // (a space before each `+`: C reads 0x85fe+a26 as one number, the `e+` an exponent)
            let path = out.with_file_name(format!("app_{files}.c"));
            std::fs::write(&path, body.replace("+a26.", " +a26.").replace("+a8.", " +a8.")).map_err(|e| format!("{}: {e}", path.display()))?;
            writeln!(c, "void {f}(void);").unwrap();
            table[u][s] = Some(f);
        }
    }
    let c0 = c.len();
    c.push_str("void (*const a26_fn[][4])(void)={");
    for row in &table {
        c.push('{');
        for f in row { c.push_str(f.as_deref().unwrap_or("0")); c.push(','); }
        c.push_str("},");
    }
    c.push_str("};\n");
    writeln!(c, "const unsigned a26_units={units};const unsigned a26_scheme={};", scheme as u32).unwrap();
    // what the core (rt/core.c) looks for in a lifted module: no x86 functions, the cartridge as the one image
    writeln!(c, "#include \"modules.h\"\nconst unsigned fn_count=0;const unsigned long long fn_addrs[]={{0}};void(*const fn_ptrs[])(void*)={{0}};").unwrap();
    writeln!(c, "static const ModuleSection secs_0[]={{{{0x1000ull,0,{},{}}}}};", rom.len(), rom.len()).unwrap();
    writeln!(c, "const ModuleDef rt_modules[]={{{{\"{}\",0x1000ull,0x1000ull,{}ull,0,0,0,0,0,0,0,0,secs_0,1,0,0,0,0}}}};const unsigned rt_module_count=1;", name.replace('\\', "\\\\").replace('"', "\\\""), rom.len()).unwrap();
    c.push_str("const unsigned long long import_base=0,import_slots[]={0},import_targets[]={0};const unsigned import_count=0;\nconst char*const import_names[]={0};\n");
    let c = format!("{}{}", &c[..c0], names(c[c0..].to_string()));
    std::fs::write(out, c).map_err(|e| format!("{}: {e}", out.display()))?;
    std::fs::write(out.with_file_name("app.env"), if m800 { "OS=atari800xl\n" } else { "OS=atari2600\n" }).map_err(|e| e.to_string())?;
    eprintln!("{name}: {} bytes, {} units, {what}: {} (unit, window) functions in {files} files, {lifted} instructions lifted at every byte, {traps} bytes that do not decode as an instruction the lifter knows (each stops the app if reached)",
        rom.len(), units, table.iter().flatten().flatten().count());
    Ok(())
}

/// One (unit, window) function: a label at each of its 1024 bytes
fn function(c: &mut String, f: &str, rom: &[u8], u: usize, s: usize, scheme: Scheme, m800: bool) -> (usize, usize) {
    // the 2600: window s of 0x1000-0x1FFF (A13-A15 mirrors); the 800XL: the 16 KB cartridge fixed at 0x8000-0xBFFF,
    // unit u at 0x8000 + u KB, and an interrupt (the VBI's or a DLI's NMI) looked for before every instruction
    let base = if m800 { 0x8000u16 + (u as u16) * 1024 } else { 0x1000u16 | (s as u16) << 10 };
    let byte = |o: usize| rom[u * 1024 + o];
    let sw = !m800 && switchable(scheme, s);
    // the program counter's top bits: the 2600's A13-A15 (a26.hi), kept apart; the 800XL's are its own
    let (hi, lines) = if m800 { ("", 0xFFFFu16) } else { ("a26.hi|", 0x1FFFu16) };
    let (mut lifted, mut traps) = (0, 0);
    writeln!(c, "void {f}(void){{\ntop:switch(a26.pc&0x3FF){{").unwrap();
    for o in 0..1024 { write!(c, "case {o}:goto L{o:03x};").unwrap(); if o % 16 == 15 { c.push('\n'); } }
    c.push_str("}\n");
    // a transfer whose target is only known when it runs: the same window and unit go on here, anything else returns
    if m800 { writeln!(c, "dyn:if((a26.pc&0xFC00)==0x{base:04x})goto top;return;").unwrap(); }
    else { writeln!(c, "dyn:a26.hi=a26.pc&0xE000;if(((a26.pc>>10)&7)=={}&&a26.map[{s}]=={u})goto top;return;", 4 | s).unwrap(); }
    for o in 0..1024usize {
        let pc = base | o as u16;
        write!(c, "L{o:03x}:").unwrap();
        if m800 { write!(c, "if(__builtin_expect(a26.cyc>=a26_event,0)){{a26.pc=0x{pc:04x};return;}}").unwrap(); }
        let opc = byte(o);
        let Some((mn, mode, cyc, cross)) = op(opc) else {
            writeln!(c, "a26.pc=0x{pc:04x};a26_trap(\"opcode 0x{opc:02x}\");").unwrap();
            traps += 1; continue;
        };
        let n = size(mode) as usize;
        lifted += 1;
        // the operand: bytes known now, or, for an instruction that ends in the next window (whose unit is only known
        // when it runs), read from the cartridge then (PEEK)
        // (on the 800XL the next unit is fixed: its bytes are known, but for an instruction past the cartridge's end)
        let known = if m800 { u * 1024 + o + n <= rom.len() } else { o + n <= 1024 };
        let at = |k: usize| rom[u * 1024 + o + k];
        let b1 = if n > 1 && known { at(1) } else { 0 };
        let w = if n > 2 && known { u16::from(b1) | u16::from(at(2)) << 8 } else { 0 };
        // (the 2600's window at 0x1000-0x1FFF; the 800XL's addresses as they are)
        let peek = |k: u16| format!("PEEK(0x{:04x})", if m800 { pc.wrapping_add(k) } else { pc.wrapping_add(k) & 0x1FFF | 0x1000 });
        let bs = if known { format!("0x{b1:02x}") } else { peek(1) };
        let ws = if known { format!("0x{w:04x}") } else { format!("((u16)({}|{}<<8))", peek(1), peek(2)) };
        let next = pc.wrapping_add(n as u16);
        let after = |c: &mut String| {
            // the next instruction: the following label, or out of this window
            if o + n < 1024 { if n > 1 { write!(c, "goto L{:03x};", o + n).unwrap(); } }
            else if m800 { write!(c, "a26.pc=0x{next:04x};return;").unwrap(); }
            else { write!(c, "a26.pc=(u16)(a26.hi|0x{:04x});return;", next & 0x1FFF).unwrap(); }
        };
        // a jump to a known address: a goto within this window, or back to the dispatcher. The 6507 has 13 address lines
        // but a 16-bit program counter: a JMP or JSR sets its top three bits (a26.hi; the game runs at 0xF000, or
        // 0xD000, a mirror of 0x1000), which the return addresses it pushes keep; a branch leaves them as they are
        let jump = |c: &mut String, t: u16, abs: bool| {
            if m800 {
                if t & 0xFC00 == base { write!(c, "goto L{:03x};", t & 0x3FF).unwrap(); } else { write!(c, "a26.pc=0x{t:04x};return;").unwrap(); }
                return;
            }
            if abs { write!(c, "a26.hi=0x{:04x};", t & 0xE000).unwrap(); }
            let t = t & 0x1FFF;
            if t & 0x1000 != 0 && usize::from((t >> 10) & 3) == s { write!(c, "goto L{:03x};", t & 0x3FF).unwrap(); } else { write!(c, "a26.pc=(u16)(a26.hi|0x{t:04x});return;").unwrap(); }
        };
        let mut e = String::new();
        // the effective address into `ea` (and the page-crossing cycle when the instruction counts it)
        let ea = |e: &mut String| -> bool {
            match mode {
                Mode::Zp => write!(e, "u16 ea={bs};").unwrap(),
                Mode::Zpx => write!(e, "u16 ea=(u8)({bs}+a26.x);").unwrap(),
                Mode::Zpy => write!(e, "u16 ea=(u8)({bs}+a26.y);").unwrap(),
                Mode::Abs => write!(e, "u16 ea={ws};").unwrap(),
                Mode::Abx | Mode::Aby => {
                    let r = if mode == Mode::Abx { "a26.x" } else { "a26.y" };
                    write!(e, "u16 ea=(u16)({ws}+{r});").unwrap();
                    if cross { write!(e, "if((({ws})&0xFF)+{r}>0xFF)a26.cyc++;").unwrap(); }
                }
                Mode::Izx => write!(e, "u8 p_=(u8)({bs}+a26.x);u16 ea=(u16)(RD(p_)|RD((u8)(p_+1))<<8);").unwrap(),
                Mode::Izy => {
                    write!(e, "u16 b_=(u16)(RD({bs})|RD((u8)(({bs})+1))<<8);u16 ea=(u16)(b_+a26.y);").unwrap();
                    if cross { e.push_str("if(((b_&0xFF)+a26.y)>0xFF)a26.cyc++;"); }
                }
                _ => return false,
            }
            true
        };
        // may this access switch a bank of this window? then look after it
        let may_switch = sw && match mode { Mode::Abs => !known || hotspot(scheme, w), Mode::Abx | Mode::Aby | Mode::Izx | Mode::Izy => true, _ => false };
        let check = |e: &mut String| { if may_switch { write!(e, "if(a26.map[{s}]!={u}){{a26.pc=(u16)(a26.hi|0x{:04x});return;}}", next & 0x1FFF).unwrap(); } };
        let cy = cyc as u32;
        match mn {
            // reads: the access on the last cycle
            "LDA" | "LDX" | "LDY" | "LAX" | "ORA" | "AND" | "EOR" | "ADC" | "SBC" | "CMP" | "CPX" | "CPY" | "BIT" | "NOP" if mode != Mode::Imp => {
                let v = if mode == Mode::Imm { bs.clone() } else { e.push('{'); ea(&mut e); write!(e, "a26.cyc+={};", cy - 1).unwrap(); "RD(ea)".into() };
                if mode == Mode::Imm { write!(e, "{{a26.cyc+={cy};").unwrap(); }
                write!(e, "u8 v=(u8){v};").unwrap();
                match mn {
                    "LDA" => e.push_str("a26.a=v;NZ(v);"), "LDX" => e.push_str("a26.x=v;NZ(v);"), "LDY" => e.push_str("a26.y=v;NZ(v);"),
                    "LAX" => e.push_str("a26.a=a26.x=v;NZ(v);"),
                    "ORA" => e.push_str("a26.a|=v;NZ(a26.a);"), "AND" => e.push_str("a26.a&=v;NZ(a26.a);"), "EOR" => e.push_str("a26.a^=v;NZ(a26.a);"),
                    "ADC" => e.push_str("ADC(v);"), "SBC" => e.push_str("SBC(v);"),
                    "CMP" => e.push_str("CMP(a26.a,v);"), "CPX" => e.push_str("CMP(a26.x,v);"), "CPY" => e.push_str("CMP(a26.y,v);"),
                    "BIT" => e.push_str("a26.n=v>>7;a26.v=(v>>6)&1;a26.z=(a26.a&v)==0;"),
                    _ => e.push_str("(void)v;"),
                }
                if mode != Mode::Imm { e.push_str("a26.cyc++;"); }
                check(&mut e); e.push('}');
            }
            "STA" | "STX" | "STY" | "SAX" => {
                let v = match mn { "STA" => "a26.a", "STX" => "a26.x", "STY" => "a26.y", _ => "a26.a&a26.x" };
                e.push('{'); ea(&mut e);
                write!(e, "a26.cyc+={};WR(ea,(u8)({v}));a26.cyc++;", cy - 1).unwrap();
                check(&mut e); e.push('}');
            }
            "ASL" | "LSR" | "ROL" | "ROR" if mode == Mode::Acc => { write!(e, "a26.cyc+={cy};a26.a={mn}(a26.a);").unwrap(); }
            "ASL" | "LSR" | "ROL" | "ROR" | "INC" | "DEC" | "SLO" | "RLA" | "SRE" | "RRA" | "DCP" | "ISB" => {
                // read on the third-last cycle, the old value written back, then the new one on the last
                e.push('{'); ea(&mut e);
                write!(e, "a26.cyc+={};u8 v=RD(ea);a26.cyc++;WR(ea,v);a26.cyc++;", cy - 3).unwrap();
                match mn {
                    "INC" => e.push_str("v++;NZ(v);"), "DEC" => e.push_str("v--;NZ(v);"),
                    "ASL" | "LSR" | "ROL" | "ROR" => write!(e, "v={mn}(v);").unwrap(),
                    "SLO" => e.push_str("v=ASL(v);a26.a|=v;NZ(a26.a);"), "RLA" => e.push_str("v=ROL(v);a26.a&=v;NZ(a26.a);"),
                    "SRE" => e.push_str("v=LSR(v);a26.a^=v;NZ(a26.a);"), "RRA" => e.push_str("v=ROR(v);ADC(v);"),
                    "DCP" => e.push_str("v--;CMP(a26.a,v);"), _ => e.push_str("v++;SBC(v);"),
                }
                e.push_str("WR(ea,v);a26.cyc++;");
                check(&mut e); e.push('}');
            }
            "ANC" => write!(e, "a26.cyc+=2;a26.a&={bs};NZ(a26.a);a26.c=a26.n;").unwrap(),
            "ALR" => write!(e, "a26.cyc+=2;a26.a=LSR(a26.a&{bs});").unwrap(),
            "ARR" => write!(e, "a26.cyc+=2;ARR({bs});").unwrap(),
            "SBX" => write!(e, "a26.cyc+=2;{{u8 t=a26.a&a26.x;a26.c=t>={bs};a26.x=(u8)(t-{bs});NZ(a26.x);}}").unwrap(),
            "NOP" => write!(e, "a26.cyc+={cy};").unwrap(),
            "CLC" => e.push_str("a26.cyc+=2;a26.c=0;"), "SEC" => e.push_str("a26.cyc+=2;a26.c=1;"),
            "CLI" => e.push_str("a26.cyc+=2;a26.i=0;"), "SEI" => e.push_str("a26.cyc+=2;a26.i=1;"),
            "CLV" => e.push_str("a26.cyc+=2;a26.v=0;"), "CLD" => e.push_str("a26.cyc+=2;a26.d=0;"), "SED" => e.push_str("a26.cyc+=2;a26.d=1;"),
            "DEX" => e.push_str("a26.cyc+=2;a26.x--;NZ(a26.x);"), "DEY" => e.push_str("a26.cyc+=2;a26.y--;NZ(a26.y);"),
            "INX" => e.push_str("a26.cyc+=2;a26.x++;NZ(a26.x);"), "INY" => e.push_str("a26.cyc+=2;a26.y++;NZ(a26.y);"),
            "TAX" => e.push_str("a26.cyc+=2;a26.x=a26.a;NZ(a26.x);"), "TAY" => e.push_str("a26.cyc+=2;a26.y=a26.a;NZ(a26.y);"),
            "TSX" => e.push_str("a26.cyc+=2;a26.x=a26.s;NZ(a26.x);"), "TXA" => e.push_str("a26.cyc+=2;a26.a=a26.x;NZ(a26.a);"),
            "TXS" => e.push_str("a26.cyc+=2;a26.s=a26.x;"), "TYA" => e.push_str("a26.cyc+=2;a26.a=a26.y;NZ(a26.a);"),
            "PHA" => e.push_str("a26.cyc+=3;PUSH(a26.a);"), "PHP" => e.push_str("a26.cyc+=3;PUSH(P_GET(1));"),
            "PLA" => e.push_str("a26.cyc+=4;a26.a=PULL();NZ(a26.a);"), "PLP" => e.push_str("a26.cyc+=4;P_SET(PULL());"),
            "BPL" | "BMI" | "BVC" | "BVS" | "BCC" | "BCS" | "BNE" | "BEQ" => {
                let cond = match mn { "BPL" => "!a26.n", "BMI" => "a26.n", "BVC" => "!a26.v", "BVS" => "a26.v", "BCC" => "!a26.c", "BCS" => "a26.c", "BNE" => "!a26.z", _ => "a26.z" };
                if known {
                    let t = next.wrapping_add(b1 as i8 as u16);
                    let extra = if t & 0xFF00 != next & 0xFF00 { 2 } else { 1 };
                    write!(e, "a26.cyc+=2;if({cond}){{a26.cyc+={extra};").unwrap();
                    jump(&mut e, t, false);
                    e.push('}');
                } else {
                    write!(e, "a26.cyc+=2;if({cond}){{u16 t_=(u16)(0x{next:04x}+(signed char){bs});a26.cyc+=((t_^0x{next:04x})&0xFF00)?2:1;a26.pc=(u16)({hi}(t_&0x{lines:04x}));goto dyn;}}").unwrap();
                }
            }
            "JMP" if mode == Mode::Abs => { e.push_str("a26.cyc+=3;"); if known { jump(&mut e, w, true); } else { write!(e, "a26.pc={ws};goto dyn;").unwrap(); } c.push_str(&e); c.push('\n'); continue; }
            "JMP" => {
                // the 6502 does not carry into the pointer's high byte
                write!(e, "a26.cyc+=5;{{u16 w_={ws};a26.pc=(u16)(RD(w_)|RD((u16)((w_&0xFF00)|((w_+1)&0xFF)))<<8);}}goto dyn;").unwrap();
                c.push_str(&e); c.push('\n'); continue;
            }
            "JSR" => {
                let r = pc.wrapping_add(2);
                write!(e, "a26.cyc+=6;{{u16 r_=(u16)({hi}0x{:04x});PUSH((u8)(r_>>8));PUSH((u8)r_);}}", r & lines).unwrap();
                if known { jump(&mut e, w, true); } else { write!(e, "a26.pc={ws};goto dyn;").unwrap(); }
                c.push_str(&e); c.push('\n'); continue;
            }
            "RTS" => { e.push_str("a26.cyc+=6;{u16 l=PULL();u16 h=PULL();a26.pc=(u16)(((h<<8)|l)+1);}goto dyn;"); c.push_str(&e); c.push('\n'); continue; }
            "RTI" => { e.push_str("a26.cyc+=6;P_SET(PULL());{u16 l=PULL();u16 h=PULL();a26.pc=(u16)((h<<8)|l);}goto dyn;"); c.push_str(&e); c.push('\n'); continue; }
            "BRK" => {
                let r = pc.wrapping_add(2);
                write!(e, "a26.cyc+=7;{{u16 r_=(u16)({hi}0x{:04x});PUSH((u8)(r_>>8));PUSH((u8)r_);}}PUSH(P_GET(1));a26.i=1;a26.pc=(u16)(RD(0x{v:04x})|RD(0x{v1:04x})<<8);goto dyn;", r & lines, v = if m800 { 0xFFFEu16 } else { 0x1FFE }, v1 = if m800 { 0xFFFFu16 } else { 0x1FFF }).unwrap();
                c.push_str(&e); c.push('\n'); continue;
            }
            _ => unreachable!("{mn}"),
        }
        c.push_str(&e);
        after(c);
        c.push('\n');
    }
    c.push_str("}\n");
    (lifted, traps)
}
