// SPDX-License-Identifier: GPL-2.0-or-later
// The AArch64 front end: tools/multiisa/a2c/a2c.py ported to Rust, decoding by Capstone (capstone-sys, the C
// library built into the lifter). It writes the same C as a2c.py, byte for byte, without the LIFTER_A64_* options
// (LIFTER_A2C_NAMES=1 writes a2c's file names, for diffing). One C function per chunk (a range that starts at a
// function); direct branches are gotos, a call (bl/blr) is a nested run until the callee returns, indirect jumps
// go through a switch over the addresses that may be jumped to (adr/adrp constants, code addresses in data, jump
// tables, call targets). Errors where a2c.py raises (Unsupported, KeyError, IndexError, TypeError, ValueError,
// AttributeError) are Err(()) here, and become the same trap ("not translated: ...").
use capstone_sys as cs;
use std::collections::{BTreeSet, HashMap, HashSet};

type R<T> = Result<T, ()>;
type N = Option<String>;

const OP_REG: u32 = 1; const OP_IMM: u32 = 2; const OP_MEM: u32 = 3; const OP_FP: u32 = 4;
const SFT_LSL: u32 = 1; const SFT_MSL: u32 = 2; const SFT_LSR: u32 = 3; const SFT_ASR: u32 = 4; const SFT_ROR: u32 = 5;
const EXT_SXTB: u32 = 5; const EXT_SXTH: u32 = 6; const EXT_SXTW: u32 = 7;
const M64: i128 = (1i128 << 64) - 1;

#[derive(Clone)]
struct Op { ty: u32, reg: u32, imm: i64, fp: f64, base: u32, index: u32, disp: i32, st: u32, sv: u32, ext: u32, vas: u32, vi: i32 }
// (om: the mnemonic as decoded, for the comment; m: the one the lifter runs it as, which differs only where norm() maps it)
struct Ins { addr: u64, bytes: [u8; 4], m: String, om: String, op_str: String, ops: Vec<Op>, cc: u32, wb: bool }

static mut CSH: cs::csh = 0;
fn rname(id: u32) -> N {
    unsafe {
        let p = cs::cs_reg_name(CSH, id);
        if p.is_null() { None } else { Some(std::ffi::CStr::from_ptr(p).to_string_lossy().into_owned()) }
    }
}
fn cstr(b: &[std::ffi::c_char]) -> String {
    let u: Vec<u8> = b.iter().take_while(|&&c| c != 0).map(|&c| c as u8).collect();
    String::from_utf8_lossy(&u).into_owned()
}
fn disasm1(word: &[u8], addr: u64) -> Option<Ins> {
    unsafe {
        let mut insn: *mut cs::cs_insn = std::ptr::null_mut();
        let n = cs::cs_disasm(CSH, word.as_ptr(), 4, addr, 1, &mut insn);
        if n == 0 { return None; }
        let i = &*insn;
        let d = &*i.detail;
        let a = std::ptr::addr_of!(d.__bindgen_anon_1.arm64);
        let rd32 = |p: *const u8| -> u32 { std::ptr::read_unaligned(p as *const u32) };
        let cc = rd32(std::ptr::addr_of!((*a).cc) as *const u8);
        let wb = std::ptr::read(std::ptr::addr_of!((*a).writeback) as *const u8) != 0;
        let cnt = std::ptr::read(std::ptr::addr_of!((*a).op_count) as *const u8) as usize;
        let mut ops = Vec::new();
        for k in 0..cnt {
            let o = std::ptr::addr_of!((*a).operands[k]);
            let u = std::ptr::addr_of!((*o).__bindgen_anon_1) as *const u8;
            ops.push(Op {
                ty: rd32(std::ptr::addr_of!((*o).type_) as *const u8),
                reg: rd32(u),
                imm: std::ptr::read_unaligned(u as *const i64),
                fp: std::ptr::read_unaligned(u as *const f64),
                base: rd32(u), index: rd32(u.add(4)), disp: rd32(u.add(8)) as i32,
                st: rd32(std::ptr::addr_of!((*o).shift.type_) as *const u8),
                sv: rd32(std::ptr::addr_of!((*o).shift.value) as *const u8),
                ext: rd32(std::ptr::addr_of!((*o).ext) as *const u8),
                vas: rd32(std::ptr::addr_of!((*o).vas) as *const u8),
                vi: rd32(std::ptr::addr_of!((*o).vector_index) as *const u8) as i32,
            });
        }
        let mut bytes = [0u8; 4]; bytes.copy_from_slice(&i.bytes[..4]);
        let m = cstr(&i.mnemonic);
        let mut r = Ins { addr: i.address, bytes, om: m.clone(), m, op_str: cstr(&i.op_str), ops, cc, wb };
        cs::cs_free(insn, n);
        norm(&mut r);
        Some(r)
    }
}

// arm64e (FEAT_PAuth) and FEAT_LRCPC forms, run as kwemu runs an arm64e program, with the pointer authentication
// keys off: an authenticated branch, call, return or load is the plain one (the modifier and the PAC unread, as a
// CPU with the keys disabled does), LDAPR the LDAR it orders no more strictly than (one thread's view is the same),
// LDAPUR/STLUR the LDUR/STUR. The mnemonic is mapped here, so the analysis (labels, calls, jump tables) and one()
// see br/blr/ret/ldr; the operands Capstone gives no memory operand for are read from its text.
fn norm(i: &mut Ins) {
    let to = match i.m.as_str() {
        "braa" | "brab" | "braaz" | "brabz" => "br",
        "blraa" | "blrab" | "blraaz" | "blrabz" => "blr",
        "retaa" | "retab" => "ret",
        "ldraa" | "ldrab" => "ldr",
        "ldapr" => "ldar", "ldaprb" => "ldarb", "ldaprh" => "ldarh",
        "ldapur" => "ldur", "ldapurb" => "ldurb", "ldapurh" => "ldurh", "ldapursb" => "ldursb", "ldapursh" => "ldursh", "ldapursw" => "ldursw",
        "stlur" => "stur", "stlurb" => "sturb", "stlurh" => "sturh",
        // (LDTR*, STTR*: the unprivileged forms, which at EL0 are the program's own LDUR* and STUR*)
        "ldtr" => "ldur", "ldtrb" => "ldurb", "ldtrh" => "ldurh", "ldtrsb" => "ldursb", "ldtrsh" => "ldursh", "ldtrsw" => "ldursw",
        "sttr" => "stur", "sttrb" => "sturb", "sttrh" => "sturh",
        _ => return,
    };
    i.m = to.to_string();
    match to {
        "br" | "blr" => i.ops.truncate(1),
        "ret" => i.ops.clear(),
        _ => if !i.ops.iter().any(|o| o.ty == OP_MEM) {
            // `[xN]`, `[xN, #imm]` or `[xN, #imm]!` (an immediate offset in bytes, as Capstone prints it)
            let Some(b) = i.op_str.find('[') else { return };
            let Some(e) = i.op_str.find(']') else { return };
            let inner = &i.op_str[b + 1..e];
            let mut f = inner.split(',').map(|t| t.trim());
            let Some(base) = f.next().and_then(reg_id) else { return };
            let disp = match f.next().map(|t| t.trim_start_matches('#')) {
                None => 0,
                Some(t) => {
                    let (neg, t) = match t.strip_prefix('-') { Some(t) => (true, t), None => (false, t) };
                    let v = if let Some(h) = t.strip_prefix("0x") { i64::from_str_radix(h, 16) } else { t.parse::<i64>() };
                    let Ok(v) = v else { return };
                    if neg { -v } else { v }
                }
            };
            i.ops.retain(|o| o.ty == OP_REG);
            i.ops.push(Op { ty: OP_MEM, reg: 0, imm: 0, fp: 0.0, base, index: 0, disp: disp as i32, st: 0, sv: 0, ext: 0, vas: 0, vi: -1 });
            i.wb = i.op_str[e + 1..].trim_start().starts_with('!');
        }
    }
}
fn reg_id(name: &str) -> Option<u32> { (1..1024).find(|&k| rname(k).as_deref() == Some(name)) }
/// a half-precision immediate's bits (FMOV Hd, #imm: every such value is a normal half)
fn half_bits(f: f64) -> R<u16> {
    if f == 0.0 { return Err(()); }
    let b = f.to_bits(); let e = ((b >> 52) & 0x7ff) as i64 - 1023; let m = b & ((1u64 << 52) - 1);
    if !(-14..=15).contains(&e) || m & ((1u64 << 42) - 1) != 0 { return Err(()); }
    Ok(((b >> 63) as u16) << 15 | ((e + 15) as u16) << 10 | (m >> 42) as u16)
}

// ---- Python-like helpers ----
fn parse_imm(s: &str) -> R<i64> { let s = s.trim(); if let Some(h) = s.strip_prefix("0x") { i64::from_str_radix(h, 16).map_err(|_| ()) } else { s.parse().map_err(|_| ()) } }
fn hx(v: i128) -> String { if v < 0 { format!("-{:x}", -v) } else { format!("{:x}", v) } }
fn pyrepr(f: f64) -> String {
    let s = format!("{:?}", f);
    if let Some(p) = s.find('e') {
        let (m, e) = (&s[..p], &s[p + 1..]);
        let (sg, d) = if let Some(d) = e.strip_prefix('-') { ("-", d) } else { ("+", e) };
        return format!("{m}e{sg}{}{d}", if d.len() < 2 { "0" } else { "" });
    }
    s
}
fn ch0(n: &N) -> R<char> { n.as_deref().and_then(|s| s.chars().next()).ok_or(()) }
fn tail(n: &str) -> &str { let mut c = n.chars(); c.next(); c.as_str() }
fn pyint(s: &str) -> R<i64> {
    let t = s.trim();
    if t.is_empty() || !t.trim_start_matches(['+', '-']).chars().all(|c| c.is_ascii_digit() || c == '_') { return Err(()); }
    t.replace('_', "").parse::<i64>().map_err(|_| ())
}
fn regnum(n: &N) -> R<i64> {
    let s = n.as_deref().ok_or(())?;
    if matches!(s, "fp" | "x29" | "w29") { return Ok(29); }
    if matches!(s, "lr" | "x30" | "w30") { return Ok(30); }
    pyint(tail(s))
}
fn is64(n: &N) -> R<bool> { Ok(ch0(n)? == 'x' || matches!(n.as_deref(), Some("fp" | "lr" | "sp" | "xzr"))) }
/// A general register's name (x0-x30, w0-w30, fp, lr): a SIMD&FP scalar (b0, h0, s0, d0, q0) is not X[n]
fn gpr(n: &N) -> R<()> { if matches!(ch0(n)?, 'w' | 'x') || matches!(n.as_deref(), Some("fp" | "lr")) { Ok(()) } else { Err(()) } }
fn rr(n: &N) -> R<String> {
    match n.as_deref() {
        Some("xzr") => return Ok("0ULL".into()),
        Some("wzr") => return Ok("0U".into()),
        Some("sp") => return Ok("SP".into()),
        Some("wsp") => return Ok("((u32)SP)".into()),
        _ => {}
    }
    gpr(n)?;
    if ch0(n)? == 'w' { return Ok(format!("((u32)X[{}])", regnum(n)?)); }
    Ok(format!("X[{}]", regnum(n)?))
}
fn setr(n: &N, e: &str) -> R<String> {
    match n.as_deref() {
        Some("xzr" | "wzr") => return Ok(format!("(void)({e});")),
        Some("sp") => return Ok(format!("SP=(u64)({e});")),
        Some("wsp") => return Ok(format!("SP=(u32)({e});")),
        _ => {}
    }
    gpr(n)?;
    if ch0(n)? == 'w' { return Ok(format!("X[{}]=(u32)({e});", regnum(n)?)); }
    Ok(format!("X[{}]=(u64)({e});", regnum(n)?))
}
fn vreg(n: &N) -> R<i64> { pyint(tail(n.as_deref().ok_or(())?)) }
fn vas(v: u32) -> R<(i64, i64)> {
    Ok(match v { 1 => (1, 16), 2 => (1, 8), 5 => (2, 16), 6 => (2, 8), 9 => (4, 16), 10 => (4, 8), 12 => (8, 16), 13 => (8, 8),
                 11 => (4, 4), 8 => (2, 2), 4 => (1, 1), _ => return Err(()) })
}
fn ccs(c: u32) -> &'static str {
    ["None", "C_EQ", "C_NE", "C_HS", "C_LO", "C_MI", "C_PL", "C_VS", "C_VC", "C_HI", "C_LS", "C_GE", "C_LT", "C_GT", "C_LE", "C_AL", "C_AL"]
        .get(c as usize).copied().unwrap_or("None")
}
fn ut(es: i64) -> R<&'static str> { Ok(match es { 1 => "u8", 2 => "u16", 4 => "u32", 8 => "u64", _ => return Err(()) }) }
fn sx(v: i64, b: u32) -> i64 { let v = v & ((1i64 << b) - 1); if v >> (b - 1) != 0 { v - (1i64 << b) } else { v } }
fn adrp_target(ins: &Ins) -> u64 {
    let w = u32::from_le_bytes(ins.bytes) as i64;
    let imm = sx((((w >> 5) & 0x7ffff) << 2) | ((w >> 29) & 3), 21) << 12;
    (ins.addr & !0xfff).wrapping_add(imm as u64)
}

fn opv(o: &Op, w: u32) -> R<String> {
    let (t, s) = if w == 64 { ("u64", "i64") } else { ("u32", "i32") };
    if o.ty == OP_IMM {
        let v = (o.imm as i128) << (if o.st == SFT_LSL { o.sv } else { 0 });
        return Ok(format!("(({t})0x{}ULL)", hx(v & ((1i128 << w) - 1))));
    }
    let n = rname(o.reg); let mut v = rr(&n)?;
    if o.ext != 0 {
        let ext = match o.ext { 1 => "u8", 2 => "u16", 3 => "u32", 4 => "u64", 5 => "i8", 6 => "i16", 7 => "i32", 8 => "i64", _ => return Err(()) };
        v = if ext.starts_with('i') { format!("(({t})({s})({ext})({v}))") } else { format!("(({t})({ext})({v}))") };
        if o.st != 0 { v = format!("(({t})({v}<<{}))", o.sv); }
        return Ok(v);
    }
    v = format!("(({t}){v})");
    if o.st != 0 {
        let sh = o.sv;
        v = match o.st { SFT_LSL => format!("(({t})({v}<<{sh}))"), SFT_LSR => format!("(({t})({v}>>{sh}))"),
                         SFT_ASR => format!("(({t})(({s}){v}>>{sh}))"), SFT_ROR => format!("ROR{w}({v},{sh})"), _ => return Err(()) };
    }
    Ok(v)
}
fn ea(o: &Op) -> R<String> {
    let base = rr(&rname(o.base))?;
    if o.index != 0 {
        let mut v = rr(&rname(o.index))?;
        if o.ext != 0 {
            let ext = match o.ext { 3 => "u32", 7 => "i32", 4 => "u64", 8 => "i64", _ => return Err(()) };
            v = if ext.starts_with('i') { format!("((u64)(i64)({ext})({v}))") } else { format!("((u64)({ext})({v}))") };
        }
        let s = if o.st != 0 { o.sv } else { 0 };
        return Ok(format!("({base}+({v}<<{s}))"));
    }
    Ok(format!("({base}+(u64){}LL)", o.disp))
}
fn vgen(d: i64, c: i64, es: i64, expr: &str) -> String {
    format!("{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{u64 d_=(u64)({expr});memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{d}],r_,16);}}")
}

struct Cx<'a> { ins: &'a Ins, ops: Vec<Op>, labels: &'a HashSet<u64>, cur: (u64, u64) }
impl<'a> Cx<'a> {
    fn op(&self, k: usize) -> R<&Op> { self.ops.get(k).ok_or(()) }
    fn rn(&self, k: usize) -> R<N> { Ok(rname(self.op(k)?.reg)) }
    fn vec(&self, k: usize) -> R<bool> { let o = self.op(k)?; Ok(o.ty == OP_REG && ch0(&rname(o.reg))? == 'v') }
    fn vr(&self, k: usize) -> R<i64> { vreg(&self.rn(k)?) }
    fn r0c(&self, k: usize) -> R<char> { ch0(&self.rn(k)?) }
    // (a branch target is Capstone's signed immediate, as in a2c.py)
    fn lab(&self, t: i64) -> String {
        if self.cur.0 as i128 <= t as i128 && (t as i128) < self.cur.1 as i128 && self.labels.contains(&(t as u64)) { format!("goto L{t:x};") } else { format!("return 0x{}ULL;", hx(t as i128)) }
    }
    fn vlane(&self, n: i64, es: i64, t: &str, expr: &str, idx: i64) -> R<String> {
        let boff = if idx >= 0 { format!("{}", idx * es) } else { format!("i*{es}") };
        Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{};i++){{{t} a_,b_,d_;memcpy(&a_,VR[{}]+i*{es},{es});memcpy(&b_,VR[{}]+{boff},{es});d_=({t})({expr});memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{}],r_,16);}}",
            n / es, self.vr(1)?, self.vr(2)?, self.vr(0)?))
    }
}

// An LSE atomic's mnemonic (FEAT_LSE: what arm64e code, built for ARMv8.3, uses for every atomic): (kind, its
// operation for LD<op>/ST<op>, access bytes: 1 or 2 by suffix, else 0 for the register's width). The acquire and
// release letters change nothing for one access.
fn lse(m: &str) -> Option<(&'static str, &'static str, i64)> {
    const OPS: [&str; 8] = ["add", "clr", "eor", "set", "smax", "smin", "umax", "umin"];
    let (kind, op, rest) = if let Some(r) = m.strip_prefix("casp") { ("casp", "", r) }
        else if let Some(r) = m.strip_prefix("cas") { ("cas", "", r) }
        else if let Some(r) = m.strip_prefix("swp") { ("swp", "", r) }
        else {
            let (k, r) = if let Some(r) = m.strip_prefix("ld") { ("ld", r) } else if let Some(r) = m.strip_prefix("st") { ("st", r) } else { return None };
            let op = OPS.iter().find(|o| r.starts_with(*o))?;
            (k, *op, &r[op.len()..])
        };
    let (rest, sz) = if kind != "casp" && rest.ends_with('b') { (&rest[..rest.len() - 1], 1) }
        else if kind != "casp" && rest.ends_with('h') { (&rest[..rest.len() - 1], 2) } else { (rest, 0) };
    if !matches!(rest, "" | "a" | "l" | "al") { return None; }
    Some((kind, op, sz))
}

fn one(cx: &mut Cx, m0: &str, a: u64, nx: u64) -> R<String> {
    let ins = cx.ins;
    let mut m: String = m0.to_string();
    let w: u32 = if !cx.ops.is_empty() && cx.ops[0].ty == OP_REG && is64(&cx.rn(0)?)? { 64 } else { 32 };
    let (t_, s_) = if w == 64 { ("u64", "i64") } else { ("u32", "i32") };
    let (tt, ss) = (t_, s_);
    let sfx = w.to_string();
    let cc = ccs(ins.cc);
    macro_rules! V { ($k:expr) => { opv(cx.op($k)?, w)? } }
    macro_rules! rn { ($k:expr) => { cx.rn($k)? } }
    macro_rules! vr { ($k:expr) => { cx.vr($k)? } }
    macro_rules! vec { ($k:expr) => { cx.vec($k)? } }
    macro_rules! c0 { ($k:expr) => { cx.r0c($k)? } }
    let mm = m.as_str();
    if mm == "nop" || mm == "dmb" || mm == "dsb" || mm == "isb" || mm == "clrex" || mm == "hint" || matches!(mm, "prfm" | "prfum") { return Ok(";".into()); }
    // hints Capstone shows by name: no-ops for a program (BTI, and pointer authentication in the HINT space, which a
    // CPU without it runs as NOP)
    if matches!(mm, "bti" | "paciasp" | "autiasp" | "pacibsp" | "autibsp" | "paciaz" | "autiaz" | "pacibz" | "autibz" | "pacia1716" | "autia1716"
                 | "pacib1716" | "autib1716" | "xpaclri" | "yield" | "csdb" | "esb") { return Ok(";".into()); }
    // the arm64e forms outside the HINT space, with the keys off (as kwemu runs them): PAC* and AUT* leave the
    // pointer as it is; XPACI/XPACD strip the PAC field as Linux's 48-bit address space with top-byte-ignore has it
    // (bits 54:48 set to bit 55, the top byte kept; both masks of NT_ARM_PAC_MASK are that one). PACGA is lifted
    // below, with the key 0.
    if matches!(mm, "pacia" | "pacib" | "pacda" | "pacdb" | "autia" | "autib" | "autda" | "autdb"
                 | "paciza" | "pacizb" | "pacdza" | "pacdzb" | "autiza" | "autizb" | "autdza" | "autdzb") { return Ok(";".into()); }
    if matches!(mm, "xpaci" | "xpacd") {
        let x = rr(&rn!(0))?;
        return setr(&rn!(0), &format!("({x}&~(0x7fULL<<48))|((0ULL-(({x}>>55)&1))&(0x7fULL<<48))"));
    }
    // barriers and cache maintenance by address: nothing for one program's view of its memory (DC ZVA, which writes, below)
    if matches!(mm, "isb" | "dsb" | "ssbb" | "pssbb" | "sb") || mm == "ic" || (mm == "dc" && !ins.op_str.contains("zva")) { return Ok(";".into()); }
    // (DC CVADP, which Capstone 5 shows as SYS #3, C7, C13, #1)
    if mm == "sys" && ins.op_str.starts_with("#3, c7, c13, #1,") { return Ok(";".into()); }
    // CRC32B/H/W/X and CRC32C*: the reflected CRC of the low bytes of Rm into Rn, no inversions (rt CRC32)
    if let Some(r) = mm.strip_prefix("crc32") {
        let (c, r) = match r.strip_prefix('c') { Some(r) => ("0x82f63b78u", r), None => ("0xedb88320u", r) };
        let n = match r { "b" => 1, "h" => 2, "w" => 4, "x" => 8, _ => return Err(()) };
        return setr(&rn!(0), &format!("CRC32({},{},{n},{c})", rr(&rn!(1))?, rr(&rn!(2))?));
    }
    // LSE atomics, as the C11 atomics of the access (a sequentially consistent one is at least as strong as each of
    // A, L and AL; a lifted program with threads gets the wasm atomics). Rs is read before Rt is written; Rt (or Rs
    // for CAS) gets the old value, zero-extended. CASP is two plain accesses (no 128-bit atomic in wasm32).
    if let Some((kind, op, bsz)) = lse(mm) {
        let mo = cx.ops.iter().find(|o| o.ty == OP_MEM).cloned().ok_or(())?;
        let regs: Vec<N> = cx.ops.iter().filter(|o| o.ty == OP_REG).map(|o| rname(o.reg)).collect();
        let r0 = regs.first().ok_or(())?;
        let sz = if bsz != 0 { bsz } else if is64(r0)? { 8 } else { 4 };
        let t = ut(sz)?; let bits = 8 * sz;
        let p = format!("MP({t},a_)");
        let mut s = format!("{{u64 a_={};", ea(&mo)?);
        match kind {
            "casp" => {
                if regs.len() != 4 { return Err(()); }
                s += &format!("{t} o0_=LD({t},a_),o1_=LD({t},a_+{sz});if(o0_==({t}){}&&o1_==({t}){}){{ST({t},a_,{});ST({t},a_+{sz},{});}}{}{}",
                    rr(&regs[0])?, rr(&regs[1])?, rr(&regs[2])?, rr(&regs[3])?, setr(&regs[0], "o0_")?, setr(&regs[1], "o1_")?);
            }
            "cas" => s += &format!("{t} e_=({t}){};ACAS({t},a_,e_,({t}){});{}",
                rr(r0)?, rr(regs.get(1).ok_or(())?)?, setr(r0, "e_")?),
            "swp" => s += &format!("{t} o_=__atomic_exchange_n({p},({t}){},__ATOMIC_SEQ_CST);{}", rr(r0)?, setr(regs.get(1).ok_or(())?, "o_")?),
            _ => {
                let rt: N = if kind == "st" { Some(if sz == 8 { "xzr".into() } else { "wzr".into() }) } else { regs.get(1).ok_or(())?.clone() };
                let v = format!("({t}){}", rr(r0)?);
                s += &match op {
                    "add" | "clr" | "eor" | "set" => {
                        let (f, v) = match op { "add" => ("add", v), "clr" => ("and", format!("({t})~{v}")), "eor" => ("xor", v), _ => ("or", v) };
                        format!("{t} o_=__atomic_fetch_{f}({p},{v},__ATOMIC_SEQ_CST);")
                    }
                    _ => {
                        // ARMW: a compare-and-swap loop in the runtime (a64.h), one load and store for the prover
                        let cmp = match op { "smax" => format!("(i{bits})v_>(i{bits})o_"), "smin" => format!("(i{bits})v_<(i{bits})o_"),
                                             "umax" => "v_>o_".into(), _ => "v_<o_".into() };
                        format!("{t} v_={v},o_;ARMW({t},a_,o_,{cmp}?v_:o_);")
                    }
                };
                s += &setr(&rt, "o_")?;
            }
        }
        return Ok(s + "}");
    }
    // FJCVTZS (FEAT_JSCVT): JavaScript's ToInt32 of a double; Z set where the conversion was exact, N, C and V clear
    if mm == "fjcvtzs" && c0!(0) == 'w' && c0!(1) == 'd' {
        return Ok(format!("{{u64 r_=FJCVTZS(VD({}));{}N=0;Z=(u32)(r_>>32)^1;C=0;V=0;}}", vr!(1), setr(&rn!(0), "(u32)r_")?));
    }
    if let Some(h) = fp16v(cx, mm)? { return Ok(h); }
    if let Some(h) = half(cx, mm)? { return Ok(h); }
    if let Some(v) = simd(cx, mm, a)? { return Ok(v); }
    if !matches!(mm, "mov" | "umov" | "smov" | "dup" | "ins" | "fmov" | "st1" | "mul" | "mla" | "mls" | "smull" | "smull2" | "umull" | "umull2"
                 | "smlal" | "smlal2" | "umlal" | "umlal2" | "sdot" | "udot") && cx.ops.iter().any(|o| o.ty == OP_REG && o.vi != -1) { return Err(()); }
    // SDOT and UDOT (DotProd): each 32-bit lane plus the dot product of its four bytes of Vn and of Vm (or of Vm's
    // group of four bytes the index names)
    if matches!(mm, "sdot" | "udot") && vec!(0) {
        let n = vas(cx.op(0)?.vas)?.1; let (d, x, y) = (vr!(0), vr!(1), vr!(2)); let vi = cx.op(2)?.vi as i64;
        let t = if mm == "sdot" { "i8" } else { "u8" };
        let yoff = if vi >= 0 { format!("{}", 4 * vi) } else { "4*i".into() };
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{};i++){{u32 s_;memcpy(&s_,VR[{d}]+4*i,4);for(int k=0;k<4;k++)s_+=(u32)((i32)({t})VR[{x}][4*i+k]*(i32)({t})VR[{y}][{yoff}+k]);memcpy(r_+4*i,&s_,4);}}memcpy(VR[{d}],r_,16);}}", n / 4));
    }
    if mm == "mov" {
        if vec!(0) && vec!(1) && cx.op(0)?.vi == -1 {
            return Ok(if vas(cx.op(0)?.vas)?.1 == 16 { format!("memcpy(VR[{}],VR[{}],16);", vr!(0), vr!(1)) }
                      else { format!("{{u64 t_;memcpy(&t_,VR[{}],8);SETV64({},t_);}}", vr!(1), vr!(0)) });
        }
        if vec!(0) && vec!(1) {
            let es = vas(cx.op(0)?.vas)?.0;
            return Ok(format!("{{u64 t_=VGET({},{es},{});memcpy(VR[{}]+{},&t_,{es});}}", vr!(1), cx.op(1)?.vi, vr!(0), es * cx.op(0)?.vi as i64));
        }
        if vec!(1) {
            let o1 = cx.op(1)?;
            let es = if let Ok(v) = vas(o1.vas) { v.0 } else {
                let re_c = find_lane(&ins.op_str).ok_or(())?;
                match re_c { 'b' => 1, 'h' => 2, 's' => 4, _ => 8 }
            };
            let t = ut(es)?;
            // (into a SIMD&FP scalar, b0-d0: the element in its low bytes, the rest of the register zero)
            if matches!(c0!(0), 'b' | 'h' | 's' | 'd') {
                return Ok(format!("{{{t} t_;memcpy(&t_,VR[{}]+{},{es});memset(VR[{}],0,16);memcpy(VR[{}],&t_,{es});}}", vr!(1), es * o1.vi as i64, vr!(0), vr!(0)));
            }
            return Ok(format!("{{{t} t_;memcpy(&t_,VR[{}]+{},{es});{}}}", vr!(1), es * o1.vi as i64, setr(&rn!(0), "t_")?));
        }
        if vec!(0) {
            let es = vas(cx.op(0)?.vas)?.0; let t = ut(es)?;
            return Ok(format!("{{{t} t_=({t}){};memcpy(VR[{}]+{},&t_,{es});}}", rr(&rn!(1))?, vr!(0), es * cx.op(0)?.vi as i64));
        }
        return setr(&rn!(0), &V!(1));
    }
    if matches!(mm, "add" | "sub") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let t = ut(es)?; let op = if mm == "add" { "+" } else { "-" };
        return cx.vlane(n, es, t, &format!("a_{op}b_"), -1);
    }
    if mm == "mul" && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let t = ut(es)?;
        return cx.vlane(n, es, t, "(u32)a_*b_", cx.op(2)?.vi as i64);   // ((u32): u16 * u16 would be int * int, which overflows)
    }
    if matches!(mm, "mla" | "mls") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let t = ut(es)?; let d = vr!(0);
        let vi = cx.op(2)?.vi as i64;
        let boff = if vi >= 0 { format!("{}", vi * es) } else { format!("i*{es}") };
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{};i++){{{t} a_,b_,d_;memcpy(&a_,VR[{}]+i*{es},{es});memcpy(&b_,VR[{}]+{boff},{es});memcpy(&d_,VR[{d}]+i*{es},{es});d_=({t})(d_{}(u32)a_*b_);memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{d}],r_,16);}}",
            n / es, vr!(1), vr!(2), if mm == "mla" { "+" } else { "-" }));
    }
    if matches!(mm, "add" | "sub") && c0!(0) == 'd' {   // (a scalar of the SIMD&FP registers)
        return Ok(format!("SETV64({},VD({}){}VD({}));", vr!(0), vr!(1), if mm == "add" { "+" } else { "-" }, vr!(2)));
    }
    if matches!(mm, "add" | "sub") {
        let op = if mm == "add" { "+" } else { "-" };
        return setr(&rn!(0), &format!("({tt})({}{op}{})", V!(1), V!(2)));
    }
    if matches!(mm, "adds" | "subs" | "cmp" | "cmn") {
        let k = if matches!(mm, "adds" | "subs") { 1 } else { 0 };
        let f = if matches!(mm, "adds" | "cmn") { "ADDS" } else { "SUBS" };
        let e = format!("{f}{sfx}({},{})", V!(k), V!(k + 1));
        return if k == 1 { setr(&rn!(0), &e) } else { Ok(format!("(void){e};")) };
    }
    if matches!(mm, "adc" | "adcs" | "sbc" | "sbcs") {
        let b = if matches!(mm, "adc" | "adcs") { V!(2) } else { format!("(~{})", V!(2)) };
        if matches!(mm, "adcs" | "sbcs") { return setr(&rn!(0), &format!("ADDC{sfx}({},({tt}){b},C)", V!(1))); }
        return setr(&rn!(0), &format!("({tt})({}+({tt}){b}+C)", V!(1)));
    }
    if mm == "ngc" { return setr(&rn!(0), &format!("({tt})(~{}+C)", V!(1))); }
    if mm == "ngcs" { return setr(&rn!(0), &format!("ADDC{sfx}(0,({tt})(~{}),C)", V!(1))); }
    if mm == "neg" && c0!(0) == 'd' { return Ok(format!("SETV64({},0-VD({}));", vr!(0), vr!(1))); }
    if matches!(mm, "neg" | "negs") && !vec!(0) {
        return setr(&rn!(0), &if mm == "negs" { format!("SUBS{sfx}(0,{})", V!(1)) } else { format!("({tt})(0-{})", V!(1)) });
    }
    if matches!(mm, "mvn" | "not") && vec!(0) {
        let n = vas(cx.op(0)?.vas)?.1;
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=~VR[{}][i];memcpy(VR[{}],r_,16);}}", vr!(1), vr!(0)));
    }
    if matches!(mm, "neg" | "abs") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let x = vr!(1);
        let e = if mm == "neg" { format!("0-VGET({x},{es},i)") } else { format!("(VGETS({x},{es},i)<0?0-VGET({x},{es},i):VGET({x},{es},i))") };
        return Ok(vgen(vr!(0), n / es, es, &e));
    }
    if mm == "mvn" { return setr(&rn!(0), &format!("({tt})~{}", V!(1))); }
    if matches!(mm, "and" | "orr" | "eor" | "bic" | "orn" | "ands" | "tst") && !vec!(0) {
        if mm == "tst" { return Ok(format!("(void)LOG{sfx}({}&{});", V!(0), V!(1))); }
        let b = V!(2); let v1 = V!(1);
        let e = match mm { "and" | "ands" => format!("{v1}&{b}"), "orr" => format!("{v1}|{b}"), "eor" => format!("{v1}^{b}"), "bic" => format!("{v1}&~{b}"), _ => format!("{v1}|~{b}") };
        if mm == "ands" { return setr(&rn!(0), &format!("LOG{sfx}({e})")); }
        return setr(&rn!(0), &format!("({tt})({e})"));
    }
    if mm == "orr" && vec!(0) && cx.ops.len() == 3 && vec!(2) {
        let n = vas(cx.op(0)?.vas)?.1;
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=VR[{}][i]|VR[{}][i];memcpy(VR[{}],r_,16);}}", vr!(1), vr!(2), vr!(0)));
    }
    if matches!(mm, "lsl" | "lsr" | "asr" | "ror") {
        let s = if cx.op(2)?.ty == OP_IMM { cx.op(2)?.imm.to_string() } else { format!("({}&{})", rr(&rn!(2))?, w - 1) };
        let v = format!("(({tt}){})", rr(&rn!(1))?);
        let e = match mm { "lsl" => format!("({tt})({v}<<{s})"), "lsr" => format!("({tt})({v}>>{s})"), "asr" => format!("({tt})(({ss}){v}>>{s})"), _ => format!("ROR{sfx}({v},{s})") };
        return setr(&rn!(0), &e);
    }
    if matches!(mm, "ubfx" | "sbfx" | "ubfiz" | "sbfiz" | "bfxil" | "bfi") {
        let (lsb, wid) = (cx.op(2)?.imm as i128, cx.op(3)?.imm as i128);
        if !(0..=127).contains(&wid) { return Err(()); }
        let mask = format!("(({tt})0x{}ULL)", hx((1i128 << wid) - 1)); let v = format!("(({tt}){})", rr(&rn!(1))?);
        let w_ = w as i128;
        match mm {
            "ubfx" => return setr(&rn!(0), &format!("({v}>>{lsb})&{mask}")),
            "sbfx" => return setr(&rn!(0), &format!("({tt})((({ss})({v}<<{}))>>{})", w_ - lsb - wid, w_ - wid)),
            "ubfiz" => return setr(&rn!(0), &format!("({tt})(({v}&{mask})<<{lsb})")),
            // (the sign-extended field shifted left unsigned: a negative signed value shifted left is undefined in C)
            "sbfiz" => return setr(&rn!(0), &format!("({tt})(({tt})((({ss})({v}<<{}))>>{})<<{lsb})", w_ - wid, w_ - wid)),
            _ => {}
        }
        let d = format!("(({tt}){})", rr(&rn!(0))?);
        if mm == "bfxil" { return setr(&rn!(0), &format!("({d}&~{mask})|(({v}>>{lsb})&{mask})")); }
        return setr(&rn!(0), &format!("({d}&~({tt})({mask}<<{lsb}))|({tt})(({v}&{mask})<<{lsb})"));
    }
    if matches!(mm, "sxtw" | "sxth" | "sxtb" | "uxtb" | "uxth") {
        let t = match mm { "sxtw" => "i32", "sxth" => "i16", "sxtb" => "i8", "uxtb" => "u8", _ => "u16" };
        let r1 = rr(&rn!(1))?;
        return setr(&rn!(0), &if t.starts_with('i') { format!("({tt})({ss})({t}){r1}") } else { format!("({tt})({t}){r1}") });
    }
    if mm == "extr" {
        let s = cx.op(3)?.imm;
        let e = if s != 0 { format!("({tt})((({tt}){}>>{s})|(({tt}){}<<{}))", rr(&rn!(2))?, rr(&rn!(1))?, w as i64 - s) } else { rr(&rn!(2))? };
        return setr(&rn!(0), &e);
    }
    // (CLS of a lane: the lane sign-extended to s, the leading zeros of s^(s>>1) are the sign's run, the sign bit too)
    if matches!(mm, "cls" | "clz") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let x = vr!(1); let z = 64 - 8 * es;
        let e = if mm == "clz" { format!("CLZ64(VGET({x},{es},i))-{z}") } else { format!("CLZ64((u64)(VGETS({x},{es},i)^(VGETS({x},{es},i)>>1)))-{}", z + 1) };
        return Ok(vgen(vr!(0), n / es, es, &e));
    }
    if mm == "clz" { return setr(&rn!(0), &format!("CLZ{sfx}({})", rr(&rn!(1))?)); }
    // CLS: the leading zeros of x<N-1:1> EOR x<N-2:0>, an N-1-bit value (its top bit cleared here, so one less)
    if mm == "cls" {
        let x = format!("(({tt}){})", rr(&rn!(1))?);
        return setr(&rn!(0), &format!("({tt})(CLZ{sfx}(({tt})({x}^({x}>>1))&(({tt})~({tt})0>>1))-1)"));
    }
    if mm == "bfc" {
        let (lsb, wid) = (cx.op(1)?.imm as i128, cx.op(2)?.imm as i128);
        if !(1..=64).contains(&wid) { return Err(()); }
        return setr(&rn!(0), &format!("(({tt}){})&~({tt})(0x{}ULL<<{lsb})", rr(&rn!(0))?, hx((1i128 << wid) - 1)));
    }
    if mm == "mul" { return setr(&rn!(0), &format!("({tt})({}*{})", V!(1), V!(2))); }
    if mm == "madd" { return setr(&rn!(0), &format!("({tt})({}+{}*{})", V!(3), V!(1), V!(2))); }
    if mm == "msub" { return setr(&rn!(0), &format!("({tt})({}-{}*{})", V!(3), V!(1), V!(2))); }
    if mm == "mneg" { return setr(&rn!(0), &format!("({tt})(0-{}*{})", V!(1), V!(2))); }
    if matches!(mm, "umull" | "smull" | "umaddl" | "smaddl") && !vec!(0) {
        let p = if mm.starts_with('u') { format!("((u64)(u32){}*(u64)(u32){})", rr(&rn!(1))?, rr(&rn!(2))?) }
                else { format!("((u64)((i64)(i32){}*(i64)(i32){}))", rr(&rn!(1))?, rr(&rn!(2))?) };
        return setr(&rn!(0), &if mm.ends_with("addl") { format!("{}+{p}", rr(&rn!(3))?) } else { p });
    }
    if mm == "umulh" { return setr(&rn!(0), &format!("(u64)(((u128){}*(u128){})>>64)", rr(&rn!(1))?, rr(&rn!(2))?)); }
    if mm == "smulh" { return setr(&rn!(0), &format!("(u64)(((i128)(i64){}*(i128)(i64){})>>64)", rr(&rn!(1))?, rr(&rn!(2))?)); }
    if matches!(mm, "udiv" | "sdiv") {
        if mm == "udiv" { return Ok(format!("{{{tt} d_={};{}}}", V!(2), setr(&rn!(0), &format!("d_?{}/d_:0", V!(1)))?)); }
        return Ok(format!("{{{ss} n_=({ss}){},d_=({ss}){};{}}}", V!(1), V!(2), setr(&rn!(0), &format!("d_==0?0:(d_==-1?({tt})(0-({tt})n_):({tt})(n_/d_))"))?));
    }
    if matches!(mm, "csel" | "csinc" | "csinv" | "csneg") {
        let v2 = V!(2);
        let b = match mm { "csel" => v2, "csinc" => format!("({tt})({v2}+1)"), "csinv" => format!("({tt})~{v2}"), _ => format!("({tt})(0-{v2})") };
        return setr(&rn!(0), &format!("{cc}?{}:{b}", V!(1)));
    }
    if mm == "cset" { return setr(&rn!(0), &format!("{cc}?1:0")); }
    if mm == "csetm" { return setr(&rn!(0), &format!("{cc}?({tt})~({tt})0:0")); }
    if mm == "cinc" { let v = V!(1); return setr(&rn!(0), &format!("{cc}?({tt})({v}+1):{v}")); }
    if mm == "cinv" { let v = V!(1); return setr(&rn!(0), &format!("{cc}?({tt})~{v}:{v}")); }
    if mm == "cneg" { let v = V!(1); return setr(&rn!(0), &format!("{cc}?({tt})(0-{v}):{v}")); }
    if matches!(mm, "ccmp" | "ccmn") {
        let f = if mm == "ccmp" { "SUBS" } else { "ADDS" };
        return Ok(format!("if({cc})(void){f}{sfx}({},{});else NZCVI({});", V!(0), V!(1), cx.op(2)?.imm));
    }
    if mm == "movk" {
        let o1 = cx.op(1)?; let s = if o1.st != 0 { o1.sv } else { 0 };
        return setr(&rn!(0), &format!("((({tt}){})&~(({tt})0xffffULL<<{s}))|(({tt})0x{}ULL<<{s})", rr(&rn!(0))?, hx(o1.imm as i128)));
    }
    if matches!(mm, "movz" | "movn") {   // (as Capstone shows them: #0 with a shift; any other is MOV)
        let o1 = cx.op(1)?; let s = if o1.st != 0 { o1.sv } else { 0 }; let nt = if mm == "movn" { "~" } else { "" };
        return setr(&rn!(0), &format!("({tt}){nt}(0x{}ULL<<{s})", hx(o1.imm as i128 & 0xffff)));
    }
    if mm == "adr" { return setr(&rn!(0), &format!("0x{}ULL", hx(cx.op(1)?.imm as i128 & M64))); }
    if mm == "adrp" { return setr(&rn!(0), &format!("0x{:x}ULL", adrp_target(ins))); }
    // ---- branches ----
    if mm == "b" { return Ok(cx.lab(cx.op(0)?.imm)); }
    if mm.starts_with("b.") { return Ok(format!("if({cc}){}", cx.lab(cx.op(0)?.imm))); }
    if matches!(mm, "cbz" | "cbnz") { return Ok(format!("if({}{}0){}", rr(&rn!(0))?, if mm == "cbz" { "==" } else { "!=" }, cx.lab(cx.op(1)?.imm))); }
    if matches!(mm, "tbz" | "tbnz") {
        return Ok(format!("if(((({})>>{})&1){}){}", rr(&rn!(0))?, cx.op(1)?.imm, if mm == "tbz" { "==0" } else { "!=0" }, cx.lab(cx.op(2)?.imm)));
    }
    if mm == "bl" { return Ok(format!("X[30]=0x{nx:x}ULL;{{u64 r_=a_run(0x{}ULL);if(UNLIKELY(r_!=0x{nx:x}ULL)){{pc=r_;goto dispatch;}}}}", hx(cx.op(0)?.imm as i128))); }
    if mm == "blr" { return Ok(format!("{{u64 t_={};X[30]=0x{nx:x}ULL;u64 r_=a_run(t_);if(UNLIKELY(r_!=0x{nx:x}ULL)){{pc=r_;goto dispatch;}}}}", rr(&rn!(0))?)); }
    if mm == "br" { return Ok(format!("pc={};goto dispatch;", rr(&rn!(0))?)); }
    if mm == "ret" { return Ok(format!("return {};", if !cx.ops.is_empty() { rr(&rn!(0))? } else { "X[30]".into() })); }
    // (svc #0x80: Darwin's system call, its number in X16; the runtime's SVC80 has the registers. Any other: Linux's,
    // which ignores the immediate)
    if mm == "svc" && cx.op(0).map(|o| o.imm).unwrap_or(0) == 0x80 { return Ok(format!("SVC80(0x{a:x}ULL);")); }
    if mm == "svc" { return Ok("X[0]=SYS(X[8],X[0],X[1],X[2],X[3],X[4],X[5]);".into()); }
    if mm == "mrs" && ins.op_str.contains("tpidr_el0") { return setr(&rn!(0), "TPIDR"); }
    if mm == "msr" && ins.op_str.contains("tpidr_el0") { return Ok(format!("TPIDR={};", rr(&rn!(1))?)); }
    // PSTATE's DIT (data-independent timing, which Apple's corecrypto sets around its constant-time code), SSBS and
    // TCO (MTE's tag check override): bits 24, 12 and 25 of PSX (a64.h), as MRS reads them; no effect on what the code
    // computes
    if matches!(mm, "mrs" | "msr") {
        let f = ins.op_str.split(", ").collect::<Vec<_>>();
        let (reg, other) = if mm == "mrs" { (f.get(1).copied().unwrap_or(""), f[0]) } else { (f[0], f.get(1).copied().unwrap_or("")) };
        if let Some(bit) = match reg { "dit" => Some(24), "ssbs" => Some(12), "tco" => Some(25), _ => None } {
            if mm == "mrs" { return setr(&rn!(0), &format!("(PSX&0x{:x}ULL)", 1u64 << bit)); }
            if let Some(i) = other.strip_prefix('#') { let v = parse_imm(i)?; return Ok(format!("PSX=(PSX&~0x{:x}ULL)|0x{:x}ULL;", 1u64 << bit, (v as u64 & 1) << bit)); }
            return Ok(format!("PSX=(PSX&~0x{m:x}ULL)|({}&0x{m:x}ULL);", rr(&rn!(1))?, m = 1u64 << bit));
        }
        // Apple's SPRR/TPRO permission register (s3_6_c15_c1_5) and TPIDR2_EL0 (SME's): read 0, writes ignored, as
        // iDroid's kernel emulates them (kernel/signals.cpp) on a CPU without them
        if matches!(reg, "s3_6_c15_c1_5" | "tpidr2_el0") { return if mm == "mrs" { setr(&rn!(0), "0") } else { Ok(";".into()) }; }
        // CTR_EL0: the cache's lines, 64 bytes (a Cortex-A72's, as MIDR_EL1)
        if mm == "mrs" && reg == "ctr_el0" { return setr(&rn!(0), "0x8444c004ULL"); }
    }
    if let Some(s) = mte(cx, mm)? { return Ok(s); }
    // ---- memory ----
    if matches!(mm, "ldr" | "ldrb" | "ldrh" | "ldrsb" | "ldrsh" | "ldrsw" | "ldur" | "ldurb" | "ldurh" | "ldursb" | "ldursh" | "ldursw"
                | "str" | "strb" | "strh" | "stur" | "sturb" | "sturh" | "ldp" | "stp" | "ldpsw" | "ldnp" | "stnp" | "ldaxr" | "ldxr" | "ldaxrb" | "ldxrb" | "ldar" | "ldarb"
                | "stlr" | "stlrb" | "stlxr" | "stxr" | "stxrb" | "stlxrb" | "ldarh" | "ldaxrh" | "ldxrh" | "stlrh" | "stlxrh" | "stxrh" | "ldaxp" | "ldxp" | "stlxp" | "stxp") {
        let mut status: Option<N> = None;
        if matches!(mm, "stlxr" | "stxr" | "stxrb" | "stlxrb" | "stlxrh" | "stxrh" | "stlxp" | "stxp") {
            status = Some(rn!(0)); cx.ops = cx.ops[1.min(cx.ops.len())..].to_vec();
            m = (match mm { "stlxr" | "stxr" => "str", "stxrb" | "stlxrb" => "strb", "stlxp" | "stxp" => "stp", _ => "strh" }).to_string();
        }
        m = match m.as_str() { "ldaxr" | "ldxr" | "ldar" => "ldr".into(), "ldaxrb" | "ldxrb" | "ldarb" => "ldrb".into(), "ldaxrh" | "ldxrh" | "ldarh" => "ldrh".into(), "ldaxp" | "ldxp" => "ldp".into(),
                               "stlr" => "str".into(), "stlrb" => "strb".into(), "stlrh" => "strh".into(), _ => m };
        m = m.replace("ldur", "ldr").replace("stur", "str");
        m = match m.as_str() { "ldnp" => "ldp".into(), "stnp" => "stp".into(), _ => m };
        let m = m.as_str();
        let regs: Vec<N> = cx.ops.iter().filter(|o| o.ty == OP_REG).map(|o| rname(o.reg)).collect();
        let mem = cx.ops.iter().find(|o| o.ty == OP_MEM).cloned();
        let mut post: Vec<Op> = cx.ops.iter().filter(|o| o.ty == OP_IMM).cloned().collect();
        let mut s;
        if let Some(mo) = &mem {
            s = format!("{{u64 a_={};", if !post.is_empty() { rr(&rname(mo.base))? } else { ea(mo)? });
        } else {
            if !m.starts_with("ld") || post.len() != 1 { return Err(()); }
            s = format!("{{u64 a_=0x{}ULL;", hx(post[0].imm as i128 & M64)); post.clear();
        }
        let mut off = 0i64;
        for r in &regs {
            let k = ch0(r)?; let rs = r.as_deref().unwrap();
            let sz: i64 = if matches!(m, "ldrb" | "strb") { 1 } else if matches!(m, "ldrh" | "strh") { 2 } else if m == "ldrsb" { 1 } else if m == "ldrsh" { 2 }
                else if matches!(m, "ldrsw" | "ldpsw") { 4 }
                else if !matches!(rs, "fp" | "lr" | "xzr" | "wzr") { match k { 'x' => 8, 'w' => 4, 'q' => 16, 'd' => 8, 's' => 4, 'h' => 2, 'b' => 1, _ => 8 } }
                else if rs != "wzr" { 8 } else { 4 };
            let addr = if off != 0 { format!("a_+{off}") } else { "a_".into() };
            let tl = tail(rs);
            let vecr = "qdshb".contains(k) && !tl.is_empty() && tl.chars().all(|c| c.is_ascii_digit());
            if m.starts_with("ld") {
                if vecr { let v = vreg(r)?; s += &format!("memset(VR[{v}],0,16);memcpy(VR[{v}],G+(u32)({addr}),{sz});"); }
                else if matches!(m, "ldrsb" | "ldrsh" | "ldrsw" | "ldpsw") {
                    let t = match sz { 1 => "i8", 2 => "i16", 4 => "i32", _ => return Err(()) };
                    let b = is64(r)?;
                    s += &setr(r, &format!("({})({})LD({t},{addr})", if b { "u64" } else { "u32" }, if b { "i64" } else { "i32" }))?;
                } else { let t = ut(sz)?; s += &setr(r, &format!("LD({t},{addr})"))?; }
            } else if vecr { s += &format!("memcpy(G+(u32)({addr}),VR[{}],{sz});", vreg(r)?); }
            else { let t = ut(sz)?; s += &format!("ST({t},{addr},{});", rr(r)?); }
            off += sz;
        }
        if ins.wb {
            if let Some(mo) = &mem {
                let b = rname(mo.base);
                s += &if !post.is_empty() { setr(&b, &format!("a_+(u64){}LL", post[0].imm))? } else { setr(&b, "a_")? };
            }
        }
        if let Some(st) = status { s += &setr(&st, "0")?; }
        return Ok(s + "}");
    }
    // ---- floating point (scalar double) ----
    if mm == "fmov" {
        let d = rn!(0); let n = if cx.op(1)?.ty == OP_REG { rn!(1) } else { None };
        // (fmov v.4s/v.2s/v.2d, #imm: every lane; the upper half zero for a 64-bit arrangement)
        if cx.op(1)?.ty == OP_FP && vec!(0) {
            let (es, n) = vas(cx.op(0)?.vas)?;
            let b: u64 = match es { 4 => (cx.op(1)?.fp as f32).to_bits() as u64, 8 => cx.op(1)?.fp.to_bits(), _ => return Err(()) };
            return Ok(format!("{{u8 r_[16]={{0}};u64 b_=0x{b:x}ULL;for(int i=0;i<{};i++)memcpy(r_+i*{es},&b_,{es});memcpy(VR[{}],r_,16);}}", n / es, vr!(0)));
        }
        if cx.op(1)?.ty == OP_FP {
            let f = pyrepr(cx.op(1)?.fp);
            return Ok(if ch0(&d)? == 'd' { format!("SETD({},{f});", vreg(&d)?) } else { format!("{{float f_={f}f;u32 b_;memcpy(&b_,&f_,4);SETV32({},b_);}}", vreg(&d)?) });
        }
        let dc = ch0(&d)?;
        if dc == 'd' && ch0(&n)? == 'x' { return Ok(format!("SETV64({},{});", vreg(&d)?, rr(&n)?)); }
        if dc == 's' && ch0(&n)? == 'w' { return Ok(format!("SETV32({},{});", vreg(&d)?, rr(&n)?)); }
        if dc == 'x' && ch0(&n)? == 'd' { return setr(&d, &format!("VD({})", vreg(&n)?)); }
        if dc == 'w' && ch0(&n)? == 's' { return setr(&d, &format!("(u32)VD({})", vreg(&n)?)); }
        if dc == 'd' && ch0(&n)? == 'd' { return Ok(format!("SETV64({},VD({}));", vreg(&d)?, vreg(&n)?)); }
        if dc == 's' && ch0(&n)? == 's' { return Ok(format!("SETV32({},(u32)VD({}));", vreg(&d)?, vreg(&n)?)); }
    }
    if mm == "fcmp" {
        let f = match c0!(0) { 'd' => "FD", 's' => "FS", _ => return Err(()) };
        let b = if cx.op(1)?.ty == OP_FP { "0.0".to_string() } else { format!("{f}({})", vr!(1)) };
        return Ok(format!("FCMP({f}({}),{b});", vr!(0)));
    }
    let fop = |m: &str| match m { "fdiv" => "/", "fmul" => "*", "fadd" => "+", _ => "-" };
    if matches!(mm, "fdiv" | "fmul" | "fadd" | "fsub") && c0!(0) == 'd' {
        let (x, y) = (format!("FD({})", vr!(1)), format!("FD({})", vr!(2)));
        return Ok(format!("SETD({},FOPD({x}{}{y},{x},{y}));", vr!(0), fop(mm)));
    }
    // a fixed-point conversion (#fbits, op 2): to an integer of the value times 2^fbits, from one divided by it (the
    // general register to double form below already had it)
    if matches!(mm, "fcvtzs" | "fcvtzu" | "scvtf" | "ucvtf") && cx.ops.len() > 2 && cx.op(2)?.ty == OP_IMM
        && !(matches!(mm, "scvtf" | "ucvtf") && c0!(0) == 'd' && matches!(c0!(1), 'w' | 'x')) {
        let fb = cx.op(2)?.imm; if !(1..=64).contains(&fb) { return Err(()); }
        let p = pyrepr(2f64.powi(fb as i32)); let (d, n) = (c0!(0), c0!(1));
        if mm.starts_with("fcvtz") {
            let x = match n { 's' => format!("((double)FS({})*{p})", vr!(1)), 'd' => format!("(FD({})*{p})", vr!(1)), _ => return Err(()) };
            let u = if mm == "fcvtzu" { "U" } else { "S" };
            return match d {
                'w' => setr(&rn!(0), &format!("FCVTZ{u}32({x})")), 'x' => setr(&rn!(0), &format!("FCVTZ{u}64({x})")),
                's' => Ok(format!("SETV32({},(u32)FCVTZ{u}32({x}));", vr!(0))), 'd' => Ok(format!("SETV64({},FCVTZ{u}64({x}));", vr!(0))),
                _ => Err(()),
            };
        }
        let sg = if mm == "ucvtf" { "u" } else { "i" };
        let v = match n {
            'w' | 'x' => format!("({sg}{}){}", if n == 'x' { 64 } else { 32 }, rr(&rn!(1))?),
            's' => format!("({sg}32)(u32)VD({})", vr!(1)), 'd' => format!("({sg}64)VD({})", vr!(1)), _ => return Err(()),
        };
        return match d { 's' => Ok(format!("SETS({},(float){v}/{p}f);", vr!(0))), 'd' => Ok(format!("SETD({},(double){v}/{p});", vr!(0))), _ => Err(()) };
    }
    if matches!(mm, "ucvtf" | "scvtf") && c0!(0) == 'd' && c0!(1) == 'd' {
        return Ok(format!("SETD({},(double)({})VD({}));", vr!(0), if mm == "ucvtf" { "u64" } else { "i64" }, vr!(1)));
    }
    if matches!(mm, "ucvtf" | "scvtf") && c0!(0) == 's' && c0!(1) == 's' {
        return Ok(format!("SETS({},(float)({})(u32)VD({}));", vr!(0), if mm == "ucvtf" { "u32" } else { "i32" }, vr!(1)));
    }
    if matches!(mm, "ucvtf" | "scvtf") && c0!(0) == 'd' {
        let n = rn!(1); let t = format!("{}{}", if mm == "ucvtf" { "u" } else { "i" }, if is64(&n)? { "64" } else { "32" });
        let fb = if cx.ops.len() > 2 && cx.op(2)?.ty == OP_IMM { cx.op(2)?.imm } else { 0 };
        let div = if fb != 0 { if !(0..1024).contains(&fb) { return Err(()); } format!("/{}", pyrepr(2f64.powi(fb as i32))) } else { String::new() };
        return Ok(format!("SETD({},(double)({t}){}{div});", vr!(0), rr(&n)?));
    }
    if mm == "fcvtzu" && c0!(1) == 'd' && c0!(0) == 'w' { return setr(&rn!(0), &format!("FCVTZU32(FD({}))", vr!(1))); }
    // ---- vector ----
    if mm == "movi" && vec!(0) && vas(cx.op(0)?.vas).is_ok() && vas(cx.op(0)?.vas)?.0 < 8 {
        let (es, n) = vas(cx.op(0)?.vas)?; let o1 = cx.op(1)?; let mut v = o1.imm as i128;
        if o1.st == SFT_LSL { v <<= o1.sv; } else if o1.st == SFT_MSL { v = (v << o1.sv) | ((1i128 << o1.sv) - 1); } else if o1.st != 0 { return Err(()); }
        if es == 8 && v < 256 && v != 0 { return Err(()); }
        let t = ut(es)?;
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{};i++){{{t} e_=({t})0x{}ULL;memcpy(r_+i*{es},&e_,{es});}}memcpy(VR[{}],r_,16);}}", n / es, hx(v), vr!(0)));
    }
    if mm == "dup" && !vec!(1) {
        let (es, n) = vas(cx.op(0)?.vas)?; let t = ut(es)?;
        return Ok(format!("{{u8 r_[16]={{0}};{t} e_=({t}){};for(int i=0;i<{};i++)memcpy(r_+i*{es},&e_,{es});memcpy(VR[{}],r_,16);}}", rr(&rn!(1))?, n / es, vr!(0)));
    }
    if matches!(mm, "smull" | "smull2" | "smlal" | "smlal2" | "umull" | "umull2" | "umlal" | "umlal2") && vec!(0) {
        let (es, _n) = vas(cx.op(0)?.vas)?; let hs = es / 2; let half = if mm.ends_with('2') { 8 } else { 0 };
        let sg = mm.starts_with('s');
        let st = match (sg, hs) { (true, 1) => "i8", (true, 2) => "i16", (true, 4) => "i32", (false, 1) => "u8", (false, 2) => "u16", (false, 4) => "u32", _ => return Err(()) };
        let dt = match (sg, es) { (true, 2) => "i16", (true, 4) => "i32", (true, 8) => "i64", (false, 2) => "u16", (false, 4) => "u32", (false, 8) => "u64", _ => return Err(()) };
        let acc = mm.contains("mlal");
        let ut = format!("u{}", 8 * es);   // (the sum unsigned: a signed one overflows)
        let vi = cx.op(2)?.vi as i64;
        let boff = if vi >= 0 { format!("{}", vi * hs) } else { format!("{half}+i*{hs}") };
        return Ok(format!("{{u8 r_[16];memcpy(r_,VR[{}],16);for(int i=0;i<{};i++){{{st} a_,b_;{dt} d_;memcpy(&a_,VR[{}]+{half}+i*{hs},{hs});memcpy(&b_,VR[{}]+{boff},{hs});memcpy(&d_,r_+i*{es},{es});d_={};memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{}],r_,16);}}",
            vr!(0), 16 / es, vr!(1), vr!(2),
            if acc { format!("({dt})(({ut})d_+({ut})(({dt})a_*({dt})b_))") } else { format!("({dt})(({dt})a_*({dt})b_)") }, vr!(0)));
    }
    if matches!(mm, "addv" | "umaxv" | "uminv") {
        let (es, n) = vas(cx.op(1)?.vas)?; let t = match es { 1 => "u8", 2 => "u16", 4 => "u32", _ => return Err(()) };
        let f = match mm { "addv" => "r_+=e_", "umaxv" => "if(e_>r_)r_=e_", _ => "if(e_<r_)r_=e_" };
        let init = if mm != "addv" { "e0_" } else { "0" };
        let x = vr!(1);
        return Ok(format!("{{{t} r_,e0_,e_;memcpy(&e0_,VR[{x}],{es});r_={init};for(int i=0;i<{};i++){{memcpy(&e_,VR[{x}]+i*{es},{es});{f};}}memset(VR[{}],0,16);memcpy(VR[{}],&r_,{es});}}", n / es, vr!(0), vr!(0)));
    }
    if mm == "cnt" {
        let n = vas(cx.op(0)?.vas)?.1;
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=__builtin_popcount(VR[{}][i]);memcpy(VR[{}],r_,16);}}", vr!(1), vr!(0)));
    }
    if matches!(mm, "cmeq" | "cmhi") && vec!(2) {
        let (es, n) = vas(cx.op(0)?.vas)?; let t = ut(es)?; let op = if mm == "cmeq" { "==" } else { ">" };
        return cx.vlane(n, es, t, &format!("(a_{op}b_)?({t})~({t})0:0"), -1);
    }
    if matches!(mm, "bsl" | "bit" | "bif") {
        let n = vas(cx.op(0)?.vas)?.1;
        let (d, a_, b_) = (format!("VR[{}][i]", vr!(0)), format!("VR[{}][i]", vr!(1)), format!("VR[{}][i]", vr!(2)));
        let e = match mm { "bsl" => format!("({d}&{a_})|(~{d}&{b_})"), "bit" => format!("({d}&~{b_})|({a_}&{b_})"), _ => format!("({d}&{b_})|({a_}&~{b_})") };
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]={e};memcpy(VR[{}],r_,16);}}", vr!(0)));
    }
    if mm == "ext" {
        let n = vas(cx.op(0)?.vas)?.1; let k = cx.op(3)?.imm;
        return Ok(format!("{{u8 c_[32],r_[16]={{0}};memcpy(c_,VR[{}],{n});memcpy(c_+{n},VR[{}],{n});memcpy(r_,c_+{k},{n});memcpy(VR[{}],r_,16);}}", vr!(1), vr!(2), vr!(0)));
    }
    if mm == "umov" { return one(cx, "mov", a, nx); }
    if matches!(mm, "and" | "bic" | "orr" | "eor") && vec!(0) && cx.ops.len() == 3 && vec!(2) {
        let n = vas(cx.op(0)?.vas)?.1; let (d, x, y) = (vr!(0), vr!(1), vr!(2));
        let e = match mm { "and" => "x_&y_", "bic" => "x_&~y_", "orr" => "x_|y_", _ => "x_^y_" };
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++){{u8 x_=VR[{x}][i],y_=VR[{y}][i];r_[i]={e};}}memcpy(VR[{d}],r_,16);}}"));
    }
    if matches!(mm, "orr" | "bic" | "mvni" | "movi") && vec!(0) && cx.op(1)?.ty == OP_IMM {
        let (es, n) = vas(cx.op(0)?.vas)?; let o1 = cx.op(1)?; let mut v = o1.imm as i128;
        if o1.st == SFT_LSL { v <<= o1.sv; } else if o1.st == SFT_MSL { v = (v << o1.sv) | ((1i128 << o1.sv) - 1); } else if o1.st != 0 { return Err(()); }
        let d = vr!(0); v &= (1i128 << (8 * es)) - 1; let h = hx(v);
        let e = match mm { "orr" => format!("VGET({d},{es},i)|0x{h}ULL"), "bic" => format!("VGET({d},{es},i)&~0x{h}ULL"), "mvni" => format!("~0x{h}ULL"), _ => format!("0x{h}ULL") };
        return Ok(vgen(d, n / es, es, &e));
    }
    if mm == "movi" && c0!(0) == 'd' { return Ok(format!("SETV64({},0x{}ULL);", vr!(0), hx(cx.op(1)?.imm as i128 & M64))); }
    if matches!(mm, "cmeq" | "cmtst" | "cmhi" | "cmgt" | "cmge" | "cmhs" | "cmle" | "cmlt") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let x = vr!(1);
        // (cmle and cmlt have only the form against #0)
        if matches!(mm, "cmle" | "cmlt") && vec!(2) { return Err(()); }
        let sgs = if matches!(mm, "cmgt" | "cmge" | "cmle" | "cmlt") { "S" } else { "" };
        let y = if vec!(2) { format!("VGET{sgs}({},{es},i)", vr!(2)) } else { "0".into() };
        let xx = format!("VGET{sgs}({x},{es},i)");
        let c = match mm { "cmeq" => format!("{xx}=={y}"), "cmtst" => format!("({xx}&{y})!=0"), "cmhi" | "cmgt" => format!("{xx}>{y}"), "cmle" => format!("{xx}<={y}"), "cmlt" => format!("{xx}<{y}"), _ => format!("{xx}>={y}") };
        return Ok(vgen(vr!(0), n / es, es, &format!("({c})?~0ULL:0")));
    }
    if mm == "dup" && vec!(1) {
        let (es, n) = vas(cx.op(0)?.vas)?;
        return Ok(vgen(vr!(0), n / es, es, &format!("VGET({},{es},{})", vr!(1), cx.op(1)?.vi)));
    }
    if matches!(mm, "shl" | "sshr" | "ushr" | "ssra" | "usra") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let k = cx.op(2)?.imm; let x = vr!(1); let d = vr!(0); let b = 8 * es; let mk = k.min(b - 1);
        let e = match mm { "shl" => format!("VGET({x},{es},i)<<{k}"), "sshr" => format!("(u64)(VGETS({x},{es},i)>>{mk})"), "ushr" => format!("({k}>={b}?0:VGET({x},{es},i)>>{k})"),
                           "ssra" => format!("VGET({d},{es},i)+(u64)(VGETS({x},{es},i)>>{mk})"), _ => format!("VGET({d},{es},i)+({k}>={b}?0:VGET({x},{es},i)>>{k})") };
        return Ok(vgen(d, n / es, es, &e));
    }
    if matches!(mm, "shll" | "sshll" | "ushll" | "shll2" | "sshll2" | "ushll2") {
        let (es, n) = vas(cx.op(0)?.vas)?; let hs = es / 2; let k = cx.op(2)?.imm; let x = vr!(1);
        let off = if mm.ends_with('2') { if hs == 0 { return Err(()); } 8 / hs } else { 0 };
        let g = if mm.starts_with("ss") { "VGETS" } else { "VGET" };
        return Ok(vgen(vr!(0), n / es, es, &format!("(u64){g}({x},{hs},i+{off})<<{k}")));
    }
    if mm == "xtn" { let (es, n) = vas(cx.op(0)?.vas)?; return Ok(vgen(vr!(0), n / es, es, &format!("VGET({},{},i)", vr!(1), 2 * es))); }
    if matches!(mm, "uzp1" | "zip1") {
        let (es, n) = vas(cx.op(0)?.vas)?; let c = n / es; let (x, y) = (vr!(1), vr!(2));
        let e = if mm == "uzp1" { format!("i<{}?VGET({x},{es},2*i):VGET({y},{es},2*(i-{}))", c / 2, c / 2) } else { format!("(i&1)?VGET({y},{es},i>>1):VGET({x},{es},i>>1)") };
        return Ok(vgen(vr!(0), c, es, &e));
    }
    if matches!(mm, "smin" | "smax" | "umin" | "umax") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let g = if mm.starts_with('s') { "VGETS" } else { "VGET" }; let (x, y) = (vr!(1), vr!(2)); let op = if mm.ends_with("min") { "<" } else { ">" };
        return Ok(vgen(vr!(0), n / es, es, &format!("(u64)({g}({x},{es},i){op}{g}({y},{es},i)?{g}({x},{es},i):{g}({y},{es},i))")));
    }
    if matches!(mm, "sminv" | "smaxv") {
        let (es, n) = vas(cx.op(1)?.vas)?; let x = vr!(1); let op = if mm == "sminv" { "<" } else { ">" };
        return Ok(format!("{{i64 r_=VGETS({x},{es},0);for(int i=1;i<{};i++){{i64 e_=VGETS({x},{es},i);if(e_{op}r_)r_=e_;}}SETV64({},(u64)r_&0x{}ULL);}}", n / es, vr!(0), hx((1i128 << (8 * es)) - 1)));
    }
    if matches!(mm, "umaxp" | "uminp" | "smaxp" | "sminp" | "addp") && vec!(0) && vec!(2) {
        let (es, n) = vas(cx.op(0)?.vas)?; let c = n / es; let (x, y) = (vr!(1), vr!(2));
        let f = match &mm[1..] { "maxp" => "p_>q_?p_:q_", "minp" => "p_<q_?p_:q_", _ => "p_+q_" };
        let v = if mm.starts_with('s') { format!("i64 p_=VGETS(s_,{es},j_),q_=VGETS(s_,{es},j_+1);u64 d_=(u64)({f});") } else { format!("u64 p_=VGET(s_,{es},j_),q_=VGET(s_,{es},j_+1),d_={f};") };
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{int s_=i<{}?{x}:{y},j_=2*(i%{});{v}memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{}],r_,16);}}", c / 2, c / 2, vr!(0)));
    }
    if mm == "addp" && !vec!(0) { let x = vr!(1); return Ok(format!("SETV64({},VGET({x},8,0)+VGET({x},8,1));", vr!(0))); }
    if mm == "ushl" && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let (x, y) = (vr!(1), vr!(2)); let b = 8 * es;
        return Ok(vgen(vr!(0), n / es, es, &format!("({{i8 s_=(i8)VGET({y},{es},i);u64 v_=VGET({x},{es},i);s_>=0?(s_>={b}?0:v_<<s_):(-s_>={b}?0:v_>>-s_);}})")));
    }
    if mm == "ld1r" {
        let (es, n) = vas(cx.op(0)?.vas)?; let base = rname(cx.op(1)?.base);
        let mut s = format!("{{u64 a_={};u64 e_=0;memcpy(&e_,G+(u32)a_,{es});", rr(&base)?) + &vgen(vr!(0), n / es, es, "e_");
        if ins.wb {
            let inc = if cx.ops.len() > 2 && cx.op(2)?.ty == OP_IMM { cx.op(2)?.imm.to_string() } else if cx.ops.len() > 2 { rr(&rn!(2))? } else { es.to_string() };
            s += &setr(&base, &format!("a_+(u64)({inc})"))?;
        }
        return Ok(s + "}");
    }
    if mm == "st1" && cx.op(0)?.vi != -1 && cx.ops.len() == 2 {
        let es = vas(cx.op(0)?.vas)?.0; let base = rname(cx.op(1)?.base);
        // (post-index by the element's size: Capstone shows no third operand)
        if ins.wb { return Ok(format!("{{u64 a_={};memcpy(G+(u32)a_,VR[{}]+{},{es});{}}}", rr(&base)?, vr!(0), es * cx.op(0)?.vi as i64, setr(&base, &format!("a_+(u64)({es})"))?)); }
        return Ok(format!("memcpy(G+(u32){},VR[{}]+{},{es});", rr(&base)?, vr!(0), es * cx.op(0)?.vi as i64));
    }
    if mm == "rev" { return setr(&rn!(0), &format!("__builtin_bswap{w}({})", rr(&rn!(1))?)); }
    if matches!(mm, "fabs" | "fneg" | "fsqrt") && "sd".contains(c0!(0)) {
        let k = c0!(0); let (f, set) = if k == 's' { ("FS", "SETS") } else { ("FD", "SETD") }; let x = format!("{f}({})", vr!(1));
        let fs = if k == 's' { "f" } else { "" };
        let e = match mm { "fabs" => format!("__builtin_fabs{fs}({x})"), "fneg" => format!("-{x}"), _ => format!("FOP1{}(__builtin_sqrt{fs}({x}),{x})", k.to_ascii_uppercase()) };
        return Ok(format!("{set}({},{e});", vr!(0)));
    }
    if matches!(mm, "fdiv" | "fmul" | "fadd" | "fsub") && c0!(0) == 's' {
        let (x, y) = (format!("FS({})", vr!(1)), format!("FS({})", vr!(2)));
        return Ok(format!("SETS({},FOPS({x}{}{y},{x},{y}));", vr!(0), fop(mm)));
    }
    if matches!(mm, "ucvtf" | "scvtf") && c0!(0) == 's' {
        let n_ = rn!(1); let t = format!("{}{}", if mm == "ucvtf" { "u" } else { "i" }, if is64(&n_)? { "64" } else { "32" });
        return Ok(format!("SETS({},(float)({t}){});", vr!(0), rr(&n_)?));
    }
    if mm == "fcvt" {
        let (d, n_) = (rn!(0), rn!(1));
        if ch0(&d)? == 'd' && ch0(&n_)? == 's' { return Ok(format!("SETD({},FCVTDS(FS({})));", vreg(&d)?, vreg(&n_)?)); }
        if ch0(&d)? == 's' && ch0(&n_)? == 'd' { return Ok(format!("SETS({},FCVTSD(FD({})));", vreg(&d)?, vreg(&n_)?)); }
    }
    if mm == "fcvtzs" && c0!(0) == 'w' && "sd".contains(c0!(1)) {
        return setr(&rn!(0), &format!("FCVTZS32({}({}))", if c0!(1) == 's' { "FS" } else { "FD" }, vr!(1)));
    }
    if mm == "brk" { return Ok(format!("trap(0x{a:x}ULL,\"brk\");")); }
    if mm == "bics" { return setr(&rn!(0), &format!("LOG{sfx}({}&~{})", V!(1), V!(2))); }
    if mm == "eon" { return setr(&rn!(0), &format!("({tt})({}^~{})", V!(1), V!(2))); }
    if mm == "rbit" { return setr(&rn!(0), &format!("RBIT{sfx}({})", rr(&rn!(1))?)); }
    if mm == "rev16" && !vec!(0) { return setr(&rn!(0), &format!("({tt})REV16_64({})", rr(&rn!(1))?)); }
    if mm == "rev32" && !vec!(0) { let x = rr(&rn!(1))?; return setr(&rn!(0), &format!("((u64)__builtin_bswap32((u32)({x}>>32))<<32)|__builtin_bswap32((u32){x})")); }
    if matches!(mm, "rev16" | "rev32" | "rev64") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let g = match mm { "rev16" => 2, "rev32" => 4, _ => 8 };
        // (the elements of es bytes reversed in each container of g, each element's bytes kept in order)
        if es > 1 {
            if es >= g { return Err(()); }
            return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=VR[{}][(i/{g})*{g}+{}-((i%{g})/{es})*{es}+i%{es}];memcpy(VR[{}],r_,16);}}", vr!(1), g - es, vr!(0)));
        }
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=VR[{}][(i/{g})*{g}+{}-i%{g}];memcpy(VR[{}],r_,16);}}", vr!(1), g - 1, vr!(0)));
    }
    if matches!(mm, "smsubl" | "umsubl") {
        let p = if mm.starts_with('u') { format!("((u64)(u32){}*(u64)(u32){})", rr(&rn!(1))?, rr(&rn!(2))?) } else { format!("((u64)((i64)(i32){}*(i64)(i32){}))", rr(&rn!(1))?, rr(&rn!(2))?) };
        return setr(&rn!(0), &format!("{}-{p}", rr(&rn!(3))?));
    }
    if matches!(mm, "smnegl" | "umnegl") {
        let p = if mm.starts_with('u') { format!("((u64)(u32){}*(u64)(u32){})", rr(&rn!(1))?, rr(&rn!(2))?) } else { format!("((u64)((i64)(i32){}*(i64)(i32){}))", rr(&rn!(1))?, rr(&rn!(2))?) };
        return setr(&rn!(0), &format!("0-{p}"));
    }
    // FlagM and FlagM2: flags only
    if mm == "cfinv" { return Ok("C^=1;".into()); }
    if mm == "axflag" { return Ok("{u32 v_=V;Z|=v_;C&=v_^1;N=0;V=0;}".into()); }
    if mm == "xaflag" { return Ok("{u32 c_=C,z_=Z;N=(c_|z_)^1;Z=z_&c_;C=c_|z_;V=(c_^1)&z_;}".into()); }
    if mm == "setf8" || mm == "setf16" {
        let b = if mm == "setf8" { 7 } else { 15 }; let x = rr(&rn!(0))?;
        return Ok(format!("{{u32 t_={x};N=(t_>>{b})&1;Z=(t_&0x{:x}u)==0;V=((t_>>{})^(t_>>{b}))&1;}}", (1u32 << (b + 1)) - 1, b + 1));
    }
    if mm == "rmif" {
        let sh = cx.ops.get(1).ok_or(())?.imm; let mk = cx.ops.get(2).ok_or(())?.imm;
        let mut o = format!("{{u64 t_={};t_=(t_>>{})|(t_<<{});", rr(&rn!(0))?, sh & 63, (64 - (sh & 63)) & 63);
        if sh & 63 == 0 { o = format!("{{u64 t_={};", rr(&rn!(0))?); }
        for (k, f) in [(3, "N"), (2, "Z"), (1, "C"), (0, "V")] { if mk >> k & 1 == 1 { o += &format!("{f}=(t_>>{k})&1;"); } }
        return Ok(o + "}");
    }
    if mm == "pacga" { return setr(&rn!(0), &format!("PACGA({},{})", rr(&rn!(1))?, rr(&rn!(2))?)); }
    if mm == "mrs" {
        if ins.op_str.contains("fpcr") || ins.op_str.contains("fpsr") { return setr(&rn!(0), "0"); }
        let sr = ins.op_str.rsplit(", ").next().unwrap_or("");
        if ins.op_str.contains("dczid_el0") { return setr(&rn!(0), "0x14"); }
        if ins.op_str.contains("tpidrro_el0") { return setr(&rn!(0), "TPIDRRO"); }
        if ins.op_str.contains("cntfrq_el0") { return setr(&rn!(0), "24000000"); }
        // (also through Apple's names for the counter: ACNTPCT_EL0 s3_4_c15_c10_5, ACNTVCT_EL0 s3_4_c15_c10_6)
        if ["cntvct_el0", "cntpct_el0", "cntvctss_el0", "cntpctss_el0", "s3_4_c15_c10_5", "s3_4_c15_c10_6"].iter().any(|r| ins.op_str.ends_with(r)) { return setr(&rn!(0), "CNTVCT()"); }
        if sr == "midr_el1" { return setr(&rn!(0), "MIDR"); }
        // the ID registers (op0 3, op1 0, CRn 0, CRm 0-7), which Linux answers for a program: a64.h's, else 0
        let w = u32::from_le_bytes(ins.bytes);
        if w >> 20 == 0xd53 && (w >> 19) & 1 == 1 && (w >> 16) & 7 == 0 && (w >> 12) & 15 == 0 && (w >> 8) & 15 < 8 {
            let v = match ((w >> 8) & 15, (w >> 5) & 7) { (0, 0) => "MIDR", (0, 5) => "MPIDR", (4, 0) => "ID_AA64PFR0", (4, 1) => "ID_AA64PFR1",
                                                           (6, 0) => "ID_AA64ISAR0", (6, 1) => "ID_AA64ISAR1", (7, 2) => "ID_AA64MMFR2", _ => "0" };
            return setr(&rn!(0), v);
        }
        // RNDR, RNDRRS (FEAT_RNG): a number and NZCV 0000, success; sys.c says where the number comes from
        if matches!(sr, "rndr" | "rndrrs") { return Ok(format!("{}N=Z=C=V=0;", setr(&rn!(0), "RNDR()")?)); }
    }
    if mm == "msr" && (ins.op_str.contains("fpcr") || ins.op_str.contains("fpsr")) { return Ok(";".into()); }
    if mm == "dc" && ins.op_str.contains("zva") { return Ok(format!("memset(G+(u32)({}&~63ULL),0,64);", rr(&rname(cx.ops.last().ok_or(())?.reg))?)); }
    if mm == "fcmpe" { return one(cx, "fcmp", a, nx); }
    if mm == "fcsel" {
        let k = c0!(0);
        if k == 'd' { return Ok(format!("SETV64({},{cc}?VD({}):VD({}));", vr!(0), vr!(1), vr!(2))); }
        if k == 's' { return Ok(format!("SETV32({},{cc}?(u32)VD({}):(u32)VD({}));", vr!(0), vr!(1), vr!(2))); }
    }
    if matches!(mm, "fcvtzs" | "fcvtzu") && c0!(1) == 'd' {
        let f = if mm == "fcvtzs" { "FCVTZS64" } else { "FCVTZU64" };
        if c0!(0) == 'd' { return Ok(format!("SETV64({},{f}(FD({})));", vr!(0), vr!(1))); }
        if c0!(0) == 'x' { return setr(&rn!(0), &format!("{f}(FD({}))", vr!(1))); }
        if c0!(0) == 'w' && mm == "fcvtzu" { return setr(&rn!(0), &format!("FCVTZU32(FD({}))", vr!(1))); }
    }
    if matches!(mm, "fcvtzs" | "fcvtzu") && cx.ops.len() == 2 && "sd".contains(c0!(1)) {
        let u = if mm == "fcvtzu" { "U" } else { "S" }; let x = format!("{}({})", if c0!(1) == 's' { "FS" } else { "FD" }, vr!(1));
        return match c0!(0) {
            'w' => setr(&rn!(0), &format!("FCVTZ{u}32({x})")), 'x' => setr(&rn!(0), &format!("FCVTZ{u}64({x})")),
            's' => Ok(format!("SETV32({},(u32)FCVTZ{u}32({x}));", vr!(0))), _ => Err(()),
        };
    }
    if matches!(mm, "fmadd" | "fmsub" | "fnmadd" | "fnmsub") && "sd".contains(c0!(0)) {
        // (FMSUB a-n*m, FNMADD -a-n*m, FNMSUB -a+n*m: the operands negated, not the result, as FPMulAdd(addend, n, m) has it)
        let k = c0!(0); let (f, set, fma) = if k == 's' { ("FS", "SETS", "FMAS") } else { ("FD", "SETD", "FMAD") };
        let (x, y, z) = (format!("{f}({})", vr!(1)), format!("{f}({})", vr!(2)), format!("{f}({})", vr!(3)));
        let e = match mm { "fmadd" => format!("{fma}({z},{x},{y})"), "fmsub" => format!("{fma}({z},-{x},{y})"), "fnmadd" => format!("{fma}(-{z},-{x},{y})"), _ => format!("{fma}(-{z},{x},{y})") };
        return Ok(format!("{set}({},{e});", vr!(0)));
    }
    if mm == "fmov" && vec!(1) && cx.op(1)?.vi == 1 { return setr(&rn!(0), &format!("VGET({},8,1)", vr!(1))); }
    if mm == "fmov" && vec!(0) && cx.op(0)?.vi == 1 { return Ok(format!("{{u64 t_={};memcpy(VR[{}]+8,&t_,8);}}", rr(&rn!(1))?, vr!(0))); }
    if matches!(mm, "fneg" | "fabs") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let b = 8 * es - 1; let x = vr!(1);
        let e = if mm == "fneg" { format!("VGET({x},{es},i)^(1ULL<<{b})") } else { format!("VGET({x},{es},i)&~(1ULL<<{b})") };
        return Ok(vgen(vr!(0), n / es, es, &e));
    }
    if matches!(mm, "frintm" | "frintp" | "frintz" | "frinta" | "frintn" | "frintx" | "frinti") && "sd".contains(c0!(0)) {
        let k = c0!(0); let (f, set, sf) = if k == 's' { ("FS", "SETS", "f") } else { ("FD", "SETD", "") };
        let fnm = match mm { "frintm" => "floor", "frintp" => "ceil", "frintz" => "trunc", "frinta" => "round", "frintn" => "roundeven", "frintx" => "rint", _ => "nearbyint" };
        let x = format!("{f}({})", vr!(1));
        return Ok(format!("{set}({},FOP1{}(__builtin_{fnm}{sf}({x}),{x}));", vr!(0), k.to_ascii_uppercase()));
    }
    if matches!(mm, "shl" | "ushr" | "sshr") && c0!(0) == 'd' {
        let k = cx.op(2)?.imm; let x = format!("VD({})", vr!(1));
        let e = match mm { "shl" => format!("{x}<<{k}"), "ushr" => format!("({k}>=64?0:{x}>>{k})"), _ => format!("(u64)((i64){x}>>{})", k.min(63)) };
        return Ok(format!("SETV64({},{e});", vr!(0)));
    }
    if matches!(mm, "uqsub" | "uqadd") && !vec!(0) && "bhsd".contains(c0!(0)) {
        let es: i64 = match c0!(0) { 'b' => 1, 'h' => 2, 's' => 4, _ => 8 }; let mx = hx((1i128 << (8 * es)) - 1);
        let (x, y) = (format!("VGET({},{es},0)", vr!(1)), format!("VGET({},{es},0)", vr!(2)));
        let e = if mm == "uqsub" { format!("({x}>{y}?{x}-{y}:0)") } else { format!("({x}+{y}>0x{mx}ULL||{x}+{y}<{x}?0x{mx}ULL:{x}+{y})") };
        return Ok(format!("SETV64({},{e});", vr!(0)));
    }
    if matches!(mm, "uqsub" | "uqadd") && vec!(0) {
        let (es, n) = vas(cx.op(0)?.vas)?; let mx = hx((1i128 << (8 * es)) - 1);
        let (x, y) = (format!("VGET({},{es},i)", vr!(1)), format!("VGET({},{es},i)", vr!(2)));
        let e = if mm == "uqsub" { format!("({x}>{y}?{x}-{y}:0)") } else { format!("({x}+{y}>0x{mx}ULL||{x}+{y}<{x}?0x{mx}ULL:{x}+{y})") };
        return Ok(vgen(vr!(0), n / es, es, &e));
    }
    if mm == "zip2" {
        let (es, n) = vas(cx.op(0)?.vas)?; let c = n / es; let (x, y) = (vr!(1), vr!(2));
        return Ok(vgen(vr!(0), c, es, &format!("(i&1)?VGET({y},{es},{}+(i>>1)):VGET({x},{es},{}+(i>>1))", c / 2, c / 2)));
    }
    if mm == "uzp2" {
        let (es, n) = vas(cx.op(0)?.vas)?; let c = n / es; let (x, y) = (vr!(1), vr!(2));
        return Ok(vgen(vr!(0), c, es, &format!("i<{}?VGET({x},{es},2*i+1):VGET({y},{es},2*(i-{})+1)", c / 2, c / 2)));
    }
    if mm == "tbl" && cx.ops.len() == 3 {
        let n = vas(cx.op(0)?.vas)?.1; let (t, ix) = (vr!(1), vr!(2));
        return Ok(format!("{{u8 r_[16]={{0}};for(int i=0;i<{n};i++){{u8 k_=VR[{ix}][i];r_[i]=k_<16?VR[{t}][k_]:0;}}memcpy(VR[{}],r_,16);}}", vr!(0)));
    }
    let _ = (tt, ss);
    Err(())
}
// ---- the AdvSIMD and floating-point forms the code of Apple's compilers uses beyond the ones above (the helpers:
// rt/linux-a64/a64.h LFOP, LFMA, LRINT, FCVTI, LFCM, LSLI, LSRI). Ok(None): not one of them.
fn simd(cx: &Cx, mm: &str, a: u64) -> R<Option<String>> {
    let isv = |k: usize| -> bool { cx.op(k).ok().filter(|o| o.ty == OP_REG).and_then(|o| ch0(&rname(o.reg)).ok()) == Some('v') };
    let isr = |k: usize, c: &str| -> bool { cx.op(k).ok().filter(|o| o.ty == OP_REG).and_then(|o| ch0(&rname(o.reg)).ok()).is_some_and(|x| c.contains(x)) };
    let vr = |k: usize| cx.vr(k);
    let vi = |k: usize| cx.op(k).map(|o| o.vi as i64).unwrap_or(-1);
    let n = cx.ops.len();
    // ---- loads and stores of structures ----
    let ldst = ["ld1", "ld2", "ld3", "ld4", "st1", "st2", "st3", "st4", "ld2r", "ld3r", "ld4r"];
    if ldst.contains(&mm) && !(mm == "st1" && n == 2 && vi(0) >= 0) {
        let mpos = cx.ops.iter().position(|o| o.ty == OP_MEM).ok_or(())?;
        let regs: Vec<i64> = (0..mpos).map(vr).collect::<R<_>>()?;
        let mo = cx.op(mpos)?; if mo.disp != 0 || mo.index != 0 { return Err(()); }
        let lane = (0..mpos).map(vi).max().unwrap_or(-1); let rep = mm.ends_with('r');   // (Capstone puts a lane's index on one register of the list)
        let (es, cnt) = vas(cx.op(0)?.vas).or_else(|_| -> R<(i64, i64)> {
            Ok((match find_lane(&cx.ins.op_str).ok_or(())? { 'b' => 1, 'h' => 2, 's' => 4, _ => 8 }, 0)) })?;
        let k = regs.len() as i64; let rb = cnt;   // (a register's bytes: 8 or 16; 0 for a lane)
        let st = mm.starts_with("st");
        let structs = mm.as_bytes()[2] - b'0';   // (ld1 with 4 registers: 1, each register whole; ld4: 4, interleaved)
        let total = if lane >= 0 || rep { k * es } else { k * rb };
        let rg = regs.iter().map(|r| r.to_string()).collect::<Vec<_>>().join(",");
        let mut s = format!("{{u64 a_={};u8 t_[64];const int rg_[]={{{rg}}};", rr(&rname(mo.base))?);
        if !st { s += &format!("memcpy(t_,G+(u32)a_,{total});"); }
        if lane >= 0 {
            s += &if st { format!("for(int r=0;r<{k};r++)memcpy(t_+r*{es},VR[rg_[r]]+{},{es});", lane * es) }
                 else { format!("for(int r=0;r<{k};r++)memcpy(VR[rg_[r]]+{},t_+r*{es},{es});", lane * es) };
        } else if rep {
            s += &format!("for(int r=0;r<{k};r++){{u8 v_[16]={{0}};for(int i=0;i<{};i++)memcpy(v_+i*{es},t_+r*{es},{es});memcpy(VR[rg_[r]],v_,16);}}", rb / es);
        } else if structs == 1 {
            s += &if st { format!("for(int r=0;r<{k};r++)memcpy(t_+r*{rb},VR[rg_[r]],{rb});") }
                 else { format!("for(int r=0;r<{k};r++){{memset(VR[rg_[r]],0,16);memcpy(VR[rg_[r]],t_+r*{rb},{rb});}}") };
        } else {
            if structs as i64 != k { return Err(()); }
            s += &if st { format!("for(int i=0;i<{};i++)for(int r=0;r<{k};r++)memcpy(t_+(i*{k}+r)*{es},VR[rg_[r]]+i*{es},{es});", rb / es) }
                 else { format!("for(int r=0;r<{k};r++)memset(VR[rg_[r]],0,16);for(int i=0;i<{};i++)for(int r=0;r<{k};r++)memcpy(VR[rg_[r]]+i*{es},t_+(i*{k}+r)*{es},{es});", rb / es) };
        }
        if st { s += &format!("memcpy(G+(u32)a_,t_,{total});"); }
        if cx.ins.wb {
            let inc = match cx.ops.get(mpos + 1) { Some(o) if o.ty == OP_IMM => o.imm.to_string(), Some(o) if o.ty == OP_REG => rr(&rname(o.reg))?, _ => total.to_string() };
            s += &setr(&rname(mo.base), &format!("a_+(u64)({inc})"))?;
        }
        return Ok(Some(s + "}"));
    }
    // ---- integer lanes ----
    let wid = |k: usize| -> R<(i64, i64)> { vas(cx.op(k)?.vas) };
    let two = mm.ends_with('2') && !mm.starts_with("crc32");
    let base = if two { &mm[..mm.len() - 1] } else { mm };
    if matches!(base, "uaddl" | "saddl" | "usubl" | "ssubl" | "uabdl" | "sabdl" | "uaddw" | "saddw" | "usubw" | "ssubw" | "uabal" | "sabal") && isv(0) {
        let (es, _) = wid(0)?; let hs = es / 2; if hs == 0 { return Err(()); }
        let off = if two { 8 / hs } else { 0 };
        let g = if base.starts_with('s') { "VGETS" } else { "VGET" };
        let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let wide = base.ends_with('w');
        let xa = if wide { format!("{g}({x},{es},i)") } else { format!("{g}({x},{hs},i+{off})") };
        let ya = format!("{g}({y},{hs},i+{off})");
        let e = match &base[1..4] { "add" => format!("(u64){xa}+(u64){ya}"), "sub" => format!("(u64){xa}-(u64){ya}"),
            _ => { let ab = format!("(u64)({xa}>{ya}?{xa}-{ya}:{ya}-{xa})"); if base.ends_with("al") { format!("VGET({d},{es},i)+{ab}") } else { ab } } };
        return Ok(Some(vgen(d, 16 / es, es, &e)));
    }
    if matches!(mm, "uabd" | "sabd" | "uaba" | "saba" | "uhadd" | "shadd" | "urhadd" | "srhadd" | "uhsub" | "shsub" | "trn1" | "trn2" | "orn") && isv(0) && isv(2) {
        let (es, nb) = wid(0)?; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let g = if mm.starts_with('s') { "VGETS" } else { "VGET" };
        let (xa, ya) = (format!("{g}({x},{es},i)"), format!("{g}({y},{es},i)"));
        let e = match mm {
            "uabd" | "sabd" => format!("(u64)({xa}>{ya}?{xa}-{ya}:{ya}-{xa})"),
            "uaba" | "saba" => format!("VGET({d},{es},i)+(u64)({xa}>{ya}?{xa}-{ya}:{ya}-{xa})"),
            "uhadd" | "shadd" => format!("(u64)(({xa}+{ya})>>1)"), "urhadd" | "srhadd" => format!("(u64)(({xa}+{ya}+1)>>1)"),
            "uhsub" | "shsub" => format!("(u64)(({xa}-{ya})>>1)"),
            "trn1" | "trn2" => { let p = if mm == "trn2" { 1 } else { 0 }; format!("(i&1)?VGET({y},{es},(i&~1)+{p}):VGET({x},{es},i+{p})") }
            _ => format!("{xa}|~{ya}"),
        };
        if matches!(mm, "uhadd" | "shadd" | "urhadd" | "srhadd" | "uhsub" | "shsub") && es == 8 { return Err(()); }
        return Ok(Some(vgen(d, nb / es, es, &e)));
    }
    if matches!(base, "shrn" | "rshrn" | "addhn" | "subhn" | "raddhn" | "rsubhn") && isv(0) {
        let (hs, _) = wid(0)?; let es = 2 * hs; let (d, x) = (vr(0)?, vr(1)?); let b = 8 * hs;
        let v = if base.ends_with("shrn") {
            let k = cx.op(2)?.imm; let r = if base == "rshrn" { format!("+((u128)1<<{})", k - 1) } else { String::new() };
            format!("(u64)(((u128)VGET({x},{es},i){r})>>{k})")
        } else {
            let y = vr(2)?; let op = if base.contains("add") { "+" } else { "-" }; let r = if base.starts_with('r') { format!("+((u64)1<<{})", b - 1) } else { String::new() };
            format!("(u64)((VGET({x},{es},i){op}VGET({y},{es},i){r})>>{b})")
        };
        let c = 8 / hs; let off = if two { 8 } else { 0 };
        let keep = if two { format!("memcpy(r_,VR[{d}],8);") } else { String::new() };
        return Ok(Some(format!("{{u8 r_[16]={{0}};{keep}for(int i=0;i<{c};i++){{u64 d_={v};memcpy(r_+{off}+i*{hs},&d_,{hs});}}memcpy(VR[{d}],r_,16);}}")));
    }
    if matches!(mm, "sli" | "sri") && isv(0) {
        let (es, nb) = wid(0)?; let (d, x) = (vr(0)?, vr(1)?); let k = cx.op(2)?.imm;
        let f = if mm == "sli" { "LSLI" } else { "LSRI" };
        return Ok(Some(vgen(d, nb / es, es, &format!("{f}({},VGET({d},{es},i),VGET({x},{es},i),{k})", 8 * es))));
    }
    if (mm == "tbl" && n >= 4 || mm == "tbx" && n >= 3) && isv(0) {
        let nb = wid(0)?.1; let d = vr(0)?; let ix = vr(n - 1)?;
        let tabs: Vec<String> = (1..n - 1).map(|k| vr(k).map(|v| v.to_string())).collect::<R<_>>()?;
        let k = tabs.len();
        let miss = if mm == "tbx" { format!("VR[{d}][i]") } else { "0".into() };
        return Ok(Some(format!("{{u8 t_[64],r_[16]={{0}};const int tg_[]={{{}}};for(int r=0;r<{k};r++)memcpy(t_+16*r,VR[tg_[r]],16);for(int i=0;i<{nb};i++){{u8 k_=VR[{ix}][i];r_[i]=k_<{}?t_[k_]:{miss};}}memcpy(VR[{d}],r_,16);}}", tabs.join(","), 16 * k)));
    }
    if matches!(mm, "cmeq" | "cmhi" | "cmhs" | "cmgt" | "cmge" | "cmtst") && isr(0, "d") && isr(1, "d") && isr(2, "d") {
        let (x, y) = (format!("VD({})", vr(1)?), format!("VD({})", vr(2)?));
        let c = match mm { "cmeq" => format!("{x}=={y}"), "cmhi" => format!("{x}>{y}"), "cmhs" => format!("{x}>={y}"), "cmgt" => format!("(i64){x}>(i64){y}"), "cmge" => format!("(i64){x}>=(i64){y}"), _ => format!("({x}&{y})!=0") };
        return Ok(Some(format!("SETV64({},({c})?~0ULL:0);", vr(0)?)));
    }
    // ---- floating point on lanes ----
    let fop = |m: &str| -> Option<i32> { Some(match m { "fadd" => 0, "fsub" => 1, "fmul" => 2, "fdiv" => 3, "fmax" => 4, "fmin" => 5, "fmaxnm" => 6, "fminnm" => 7, "fabd" => 8, "fnmul" => 9, _ => return None }) };
    if let Some(k) = fop(mm) {
        if isv(0) {
            let (es, nb) = wid(0)?; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
            if mm == "fnmul" || es < 4 { return Err(()); }
            let yi = if vi(2) >= 0 { vi(2).to_string() } else { "i".into() };
            return Ok(Some(vgen(d, nb / es, es, &format!("LFOP({k},{es},VGET({x},{es},i),VGET({y},{es},{yi}))"))));
        }
        // (by element: the scalar times a lane of Vm)
        if isr(0, "sd") && isr(1, "sd") && isv(2) && vi(2) >= 0 && matches!(k, 2 | 9) {
            let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?); let es = if isr(0, "d") { 8 } else { 4 };
            return Ok(Some(if es == 8 { format!("SETV64({d},LFOP({k},8,VD({x}),VGET({y},8,{})));", vi(2)) } else { format!("SETV32({d},(u32)LFOP({k},4,(u32)VD({x}),VGET({y},4,{})));", vi(2)) }));
        }
        if isr(0, "sd") && isr(1, "sd") && isr(2, "sd") && k >= 4 {
            let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
            return Ok(Some(if isr(0, "d") { format!("SETV64({d},LFOP({k},8,VD({x}),VD({y})));") } else { format!("SETV32({d},(u32)LFOP({k},4,(u32)VD({x}),(u32)VD({y})));") }));
        }
        return Ok(None);
    }
    if matches!(mm, "fmla" | "fmls") && isr(0, "sd") && isv(2) && vi(2) >= 0 {
        let es = if isr(0, "d") { 8 } else { 4 }; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let neg = if mm == "fmls" { format!("^{}", if es == 4 { "0x80000000ULL" } else { "0x8000000000000000ULL" }) } else { String::new() };
        let e = format!("LFMA({es},VGET({d},{es},0),VGET({x},{es},0){neg},VGET({y},{es},{}))", vi(2));
        return Ok(Some(if es == 8 { format!("SETV64({d},{e});") } else { format!("SETV32({d},(u32){e});") }));
    }
    if matches!(mm, "fmla" | "fmls") && isv(0) {
        let (es, nb) = wid(0)?; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?); if es < 4 { return Err(()); }
        let yi = if vi(2) >= 0 { vi(2).to_string() } else { "i".into() };
        let neg = if mm == "fmls" { format!("^{}", if es == 4 { "0x80000000ULL" } else { "0x8000000000000000ULL" }) } else { String::new() };
        return Ok(Some(vgen(d, nb / es, es, &format!("LFMA({es},VGET({d},{es},i),VGET({x},{es},i){neg},VGET({y},{es},{yi}))"))));
    }
    // FMULX: FMUL but for 0 times infinity, which is 2 (signed); FRECPX: the exponent's complement
    if mm == "fmulx" && (isv(0) || isr(0, "sd")) {
        let (es, nb) = if isv(0) { wid(0)? } else if isr(0, "d") { (8, 8) } else { (4, 4) }; if es < 4 { return Err(()); }
        let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let (xi, yi) = (if isv(0) { "i".to_string() } else { "0".into() }, if vi(2) >= 0 { vi(2).to_string() } else if isv(0) { "i".into() } else { "0".into() });
        return Ok(Some(vgen(d, nb / es, es, &format!("LFMULX({es},VGET({x},{es},{xi}),VGET({y},{es},{yi}))"))));
    }
    if mm == "frecpx" && isr(0, "sd") {
        let es = if isr(0, "d") { 8 } else { 4 };
        return Ok(Some(vgen(vr(0)?, 1, es, &format!("LRECPX({es},VGET({},{es},0))", vr(1)?))));
    }
    let rint = |m: &str| -> Option<i32> { Some(match m { "frintn" => 0, "frintp" => 1, "frintm" => 2, "frintz" => 3, "frinta" => 4, "frintx" => 5, "frinti" => 6, _ => return None }) };
    if let Some(k) = rint(mm) {
        if !isv(0) { return Ok(None); }
        let (es, nb) = wid(0)?; if es < 4 { return Err(()); }
        return Ok(Some(vgen(vr(0)?, nb / es, es, &format!("LRINT({k},{es},VGET({},{es},i))", vr(1)?))));
    }
    if matches!(mm, "fcvtzs" | "fcvtzu" | "scvtf" | "ucvtf") && isv(0) && n == 2 {
        let (es, nb) = wid(0)?; let x = vr(1)?; if es < 4 { return Err(()); }
        let l = format!("VGET({x},{es},i)");
        let e = match (mm, es) {
            ("fcvtzs", 8) => format!("FCVTZS64(BF64({l}))"), ("fcvtzu", 8) => format!("FCVTZU64(BF64({l}))"),
            ("fcvtzs", _) => format!("(u32)FCVTZS32((double)BF32((u32){l}))"), ("fcvtzu", _) => format!("(u32)FCVTZU32((double)BF32((u32){l}))"),
            ("scvtf", 8) => format!("FB64((double)(i64){l})"), ("ucvtf", 8) => format!("FB64((double){l})"),
            ("scvtf", _) => format!("FB32((float)(i32){l})"), _ => format!("FB32((float)(u32){l})"),
        };
        return Ok(Some(vgen(vr(0)?, nb / es, es, &e)));
    }
    // (of halves: FCVTL .4s from .4h, FCVTN .4h from .4s; FCVTXN: a double to a single rounded to odd)
    if matches!(base, "fcvtl" | "fcvtn" | "fcvtxn") && isv(0) && wid(0)?.0 != if base == "fcvtl" { 8 } else { 4 } {
        let (d, x) = (vr(0)?, vr(1)?);
        if base == "fcvtl" { if wid(0)?.0 != 4 { return Err(()); } return Ok(Some(vgen(d, 4, 4, &format!("FB32(FCVTSH((u16)VGET({x},2,i+{})))", if two { 4 } else { 0 })))); }
        if wid(0)?.0 != 2 || base == "fcvtxn" { return Err(()); }
        let (off, keep) = if two { (8, format!("memcpy(r_,VR[{d}],8);")) } else { (0, String::new()) };
        return Ok(Some(format!("{{u8 r_[16]={{0}};{keep}for(int i=0;i<4;i++){{u16 d_=F2H(BF32((u32)VGET({x},4,i)));memcpy(r_+{off}+2*i,&d_,2);}}memcpy(VR[{d}],r_,16);}}")));
    }
    if base == "fcvtxn" {
        let (d, x) = (vr(0)?, vr(1)?);
        if isr(0, "s") && isr(1, "d") { return Ok(Some(format!("SETV32({d},FCVTXN(VD({x})));"))); }
        if !isv(0) { return Err(()); }
        let (off, keep) = if two { (8, format!("memcpy(r_,VR[{d}],8);")) } else { (0, String::new()) };
        return Ok(Some(format!("{{u8 r_[16]={{0}};{keep}for(int i=0;i<2;i++){{u32 d_=FCVTXN(VGET({x},8,i));memcpy(r_+{off}+4*i,&d_,4);}}memcpy(VR[{d}],r_,16);}}")));
    }
    if matches!(base, "fcvtl" | "fcvtn") && isv(0) {
        let (d, x) = (vr(0)?, vr(1)?);
        if base == "fcvtl" {
            if wid(0)?.0 != 8 { return Err(()); }
            let off = if two { 2 } else { 0 };
            return Ok(Some(vgen(d, 2, 8, &format!("FB64(FCVTDS(BF32((u32)VGET({x},4,i+{off}))))"))));
        }
        if wid(0)?.0 != 4 { return Err(()); }
        let (off, keep) = if two { (8, format!("memcpy(r_,VR[{d}],8);")) } else { (0, String::new()) };
        return Ok(Some(format!("{{u8 r_[16]={{0}};{keep}for(int i=0;i<2;i++){{u32 d_=FB32(FCVTSD(BF64(VGET({x},8,i))));memcpy(r_+{off}+4*i,&d_,4);}}memcpy(VR[{d}],r_,16);}}")));
    }
    if matches!(mm, "fcmeq" | "fcmge" | "fcmgt" | "fcmle" | "fcmlt" | "facge" | "facgt") && (isv(0) || isr(0, "sd")) {
        let (es, nb) = if isv(0) { wid(0)? } else if isr(0, "d") { (8, 8) } else { (4, 4) }; let x = vr(1)?; if es < 4 { return Err(()); }
        let k = match mm { "fcmeq" => 0, "fcmge" => 1, "fcmgt" => 2, "fcmle" => 3, "fcmlt" => 4, "facge" => 5, _ => 6 };
        let isv = |k: usize| isv(k) || isr(k, "sd");
        let y = if isv(2) { format!("VGET({},{es},i)", vr(2)?) } else if cx.op(2)?.ty == OP_FP || cx.op(2)?.ty == OP_IMM { "0".into() } else { return Err(()) };
        if (matches!(k, 3 | 4) && isv(2)) || (k >= 5 && !isv(2)) { return Err(()); }
        return Ok(Some(vgen(vr(0)?, nb / es, es, &format!("LFCM({k},{es},VGET({x},{es},i),{y})"))));
    }
    // ---- scalar floating point ----
    if matches!(mm, "fccmp" | "fccmpe") && isr(0, "sd") {
        let f = if isr(0, "d") { "FD" } else { "FS" };
        return Ok(Some(format!("if({})FCMP({f}({}),{f}({}));else NZCVI({});", ccs(cx.ins.cc), vr(0)?, vr(1)?, cx.op(2)?.imm)));
    }
    let cvt = |m: &str| -> Option<i32> { Some(match m { "fcvtns" | "fcvtnu" => 0, "fcvtps" | "fcvtpu" => 1, "fcvtms" | "fcvtmu" => 2, "fcvtas" | "fcvtau" => 4, _ => return None }) };
    if let Some(k) = cvt(mm) {
        if !(isr(0, "wx") && isr(1, "sd")) || n != 2 { return simd2(cx, mm, a); }
        let x = if isr(1, "d") { format!("FD({})", vr(1)?) } else { format!("(double)FS({})", vr(1)?) };
        let bits = if isr(0, "x") { 64 } else { 32 };
        return Ok(Some(setr(&cx.rn(0)?, &format!("FCVTI({k},{x},{bits},{})", i32::from(mm.ends_with('s'))))?));
    }
    // (FMOV between X29 or X30, which Capstone names fp and lr, and a double)
    if mm == "fmov" && n == 2 && cx.op(1)?.ty == OP_REG {
        let (d, s) = (cx.rn(0)?, cx.rn(1)?);
        if matches!(d.as_deref(), Some("fp" | "lr")) && isr(1, "d") { return Ok(Some(setr(&d, &format!("VD({})", vr(1)?))?)); }
        if matches!(s.as_deref(), Some("fp" | "lr")) && isr(0, "d") { return Ok(Some(format!("SETV64({},{});", vr(0)?, rr(&s)?))); }
    }
    // ---- NZCV ----
    if mm == "mrs" && cx.ins.op_str.ends_with("nzcv") { return Ok(Some(setr(&cx.rn(0)?, "((u64)N<<31|(u64)Z<<30|(u64)C<<29|(u64)V<<28)")?)); }
    if mm == "msr" && cx.ins.op_str.starts_with("nzcv") { let x = rr(&cx.rn(1).or_else(|_| cx.rn(0))?)?; return Ok(Some(format!("NZCVI((u32)(({x})>>28)&15);"))); }
    simd2(cx, mm, a)
}
// ---- crypto (AES, PMULL, SHA-1, SHA-256, SHA-512, SHA-3, SM3, SM4), saturating and rounding integer lanes, pairwise
// and across-lane forms, estimates ----
fn simd2(cx: &Cx, mm: &str, a: u64) -> R<Option<String>> {
    let isv = |k: usize| -> bool { cx.op(k).ok().filter(|o| o.ty == OP_REG).and_then(|o| ch0(&rname(o.reg)).ok()) == Some('v') };
    let vr = |k: usize| cx.vr(k);
    let vi = |k: usize| cx.op(k).map(|o| o.vi as i64).unwrap_or(-1);
    let wid = |k: usize| -> R<(i64, i64)> { vas(cx.op(k)?.vas) };
    // a scalar SIMD&FP register's element size (b h s d), or a vector's (es, bytes)
    let sca = |k: usize| -> Option<i64> { cx.op(k).ok().filter(|o| o.ty == OP_REG).and_then(|o| ch0(&rname(o.reg)).ok()).and_then(|c| match c { 'b' => Some(1), 'h' => Some(2), 's' => Some(4), 'd' => Some(8), _ => None }) };
    let shape = |k: usize| -> R<(i64, i64)> { if let Some(e) = sca(k) { Ok((e, e)) } else { wid(k) } };
    let n = cx.ops.len();
    let two = mm.ends_with('2') && !mm.starts_with("sha");
    let base = if two { &mm[..mm.len() - 1] } else { mm };
    let imm = |k: usize| -> R<i64> { let o = cx.op(k)?; if o.ty != OP_IMM { return Err(()); } Ok(o.imm) };
    let s = match mm {
        "udf" => format!("trap(0x{a:x}ULL,\"udf\");"),
        "aese" | "aesd" => format!("AESED({},{},{});", vr(0)?, vr(1)?, i32::from(mm == "aesd")),
        "aesmc" | "aesimc" => format!("AESMIX({},{},{});", vr(0)?, vr(1)?, i32::from(mm == "aesimc")),
        "sha1c" | "sha1p" | "sha1m" => format!("SHA1HASH({},{},{},{});", vr(0)?, vr(1)?, vr(2)?, match mm { "sha1c" => 0, "sha1p" => 1, _ => 2 }),
        "sha1h" => format!("{{u32 t_;memcpy(&t_,VR[{}],4);SETV32({},ROL32(t_,30));}}", vr(1)?, vr(0)?),
        "sha1su0" => format!("SHA1SU0({},{},{});", vr(0)?, vr(1)?, vr(2)?),
        "sha1su1" => format!("SHA1SU1({},{});", vr(0)?, vr(1)?),
        "sha256h" | "sha256h2" => format!("SHA256HASH({},{},{},{});", vr(0)?, vr(1)?, vr(2)?, i32::from(mm == "sha256h")),
        "sha256su0" => format!("SHA256SU0({},{});", vr(0)?, vr(1)?),
        "sha256su1" => format!("SHA256SU1({},{},{});", vr(0)?, vr(1)?, vr(2)?),
        "sha512h" => format!("SHA512H({},{},{});", vr(0)?, vr(1)?, vr(2)?),
        "sha512h2" => format!("SHA512H2({},{},{});", vr(0)?, vr(1)?, vr(2)?),
        "sha512su0" => format!("SHA512SU0({},{});", vr(0)?, vr(1)?),
        "sha512su1" => format!("SHA512SU1({},{},{});", vr(0)?, vr(1)?, vr(2)?),
        "sm3ss1" => format!("SM3SS1({},{},{},{});", vr(0)?, vr(1)?, vr(2)?, vr(3)?),
        "sm3tt1a" | "sm3tt1b" | "sm3tt2a" | "sm3tt2b" => format!("SM3TT({},{},{},{},{},{});", vr(0)?, vr(1)?, vr(2)?, vi(2), i32::from(mm.starts_with("sm3tt2")), i32::from(mm.ends_with('b'))),
        "sm3partw1" => format!("SM3PARTW1({},{},{});", vr(0)?, vr(1)?, vr(2)?),
        "sm3partw2" => format!("SM3PARTW2({},{},{});", vr(0)?, vr(1)?, vr(2)?),
        "sm4e" => format!("SM4R({},{},0,0);", vr(0)?, vr(1)?),
        "sm4ekey" => format!("SM4R({},{},{},1);", vr(0)?, vr(1)?, vr(2)?),
        "eor3" => vgen(vr(0)?, 16, 1, &format!("VGET({},1,i)^VGET({},1,i)^VGET({},1,i)", vr(1)?, vr(2)?, vr(3)?)),
        "bcax" => vgen(vr(0)?, 16, 1, &format!("VGET({},1,i)^(VGET({},1,i)&~VGET({},1,i))", vr(1)?, vr(2)?, vr(3)?)),
        "rax1" => vgen(vr(0)?, 2, 8, &format!("VGET({},8,i)^ROR64(VGET({},8,i),63)", vr(1)?, vr(2)?)),
        "xar" => vgen(vr(0)?, 2, 8, &format!("ROR64(VGET({},8,i)^VGET({},8,i),{})", vr(1)?, vr(2)?, imm(3)?)),
        "pmull" | "pmull2" if isv(0) => {
            let off = if two { 1 } else { 0 }; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
            if cx.ins.op_str.contains(".1q") {
                format!("{{u128 p_=CLMUL(VGET({x},8,{off}),VGET({y},8,{off}),64);memcpy(VR[{d}],&p_,16);}}")
            } else if wid(0)?.0 == 2 { vgen(d, 8, 2, &format!("(u64)CLMUL(VGET({x},1,i+{}),VGET({y},1,i+{}),8)", 8 * off, 8 * off)) } else { return Err(()) }
        }
        "pmul" if isv(0) => { let nb = wid(0)?.1; vgen(vr(0)?, nb, 1, &format!("(u64)CLMUL(VGET({},1,i),VGET({},1,i),8)", vr(1)?, vr(2)?)) }
        "rbit" if isv(0) => { let nb = wid(0)?.1; vgen(vr(0)?, nb, 1, &format!("(u64)(RBIT32((u32)VGET({},1,i))>>24)", vr(1)?)) }
        "smov" => { let o1 = cx.op(1)?; let es = vas(o1.vas).map(|v| v.0).or_else(|_| -> R<i64> { Ok(match find_lane(&cx.ins.op_str).ok_or(())? { 'b' => 1, 'h' => 2, _ => 4 }) })?;
                    setr(&cx.rn(0)?, &format!("(u64)VGETS({},{es},{})", vr(1)?, o1.vi))? }
        "xtn2" => { let (es, _) = wid(0)?; let x = vr(1)?; let d = vr(0)?;
                    format!("{{u8 r_[16];memcpy(r_,VR[{d}],8);for(int i=0;i<{};i++){{u64 t_=VGET({x},{},i);memcpy(r_+8+i*{es},&t_,{es});}}memcpy(VR[{d}],r_,16);}}", 8 / es, 2 * es) }
        _ => String::new(),
    };
    if !s.is_empty() { return Ok(Some(s)); }
    // ---- saturating and rounding integer lanes; a scalar (b h s d) is lane 0 of one, the rest of the register zero ----
    let out = |d: i64, es: i64, nb: i64, e: &str| -> String { vgen(d, nb / es, es, e) };
    if matches!(mm, "sqadd" | "sqsub" | "uqadd" | "uqsub" | "sshl" | "srshl" | "urshl" | "sqshl" | "uqshl" | "sqrshl" | "uqrshl" | "sqdmulh" | "sqrdmulh" | "sqrdmlah" | "sqrdmlsh")
        && n == 3 && (isv(2) || sca(2).is_some()) && !(matches!(mm, "uqadd" | "uqsub") && (isv(0) || sca(0).is_some()))
        || mm == "ushl" && sca(0) == Some(8) {   // (USHL: the scalar form; one() has the vector one)
        let (es, nb) = shape(0)?; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let yi = if vi(2) >= 0 { vi(2).to_string() } else { "i".into() };
        let (xa, ya) = (format!("VGET({x},{es},i)"), format!("VGET({y},{es},{yi})"));
        let sg = i32::from(!mm.starts_with('u'));
        let e = match mm {
            "sqadd" => format!("SSAT(LEXT({xa},{es},1)+LEXT({ya},{es},1),{es})"), "sqsub" => format!("SSAT(LEXT({xa},{es},1)-LEXT({ya},{es},1),{es})"),
            "sqdmulh" | "sqrdmulh" => format!("LQDMULH({es},{},0,0,{xa},{ya})", i32::from(mm == "sqrdmulh")),
            "sqrdmlah" | "sqrdmlsh" => format!("LQDMULH({es},1,{},VGET({d},{es},i),{xa},{ya})", if mm == "sqrdmlah" { 1 } else { -1 }),
            _ => {
                let rnd = i32::from(mm.contains("rshl")); let sat = if mm.starts_with("sq") { 1 } else if mm.starts_with("uq") { 2 } else { 0 };
                format!("LSHL({es},{es},{sg},{rnd},{sat},{xa},(i8)VGET({y},{es},i))")
            }
        };
        if matches!(mm, "sqdmulh" | "sqrdmulh" | "sqrdmlah" | "sqrdmlsh") && !matches!(es, 2 | 4) { return Err(()); }
        return Ok(Some(out(d, es, nb, &e)));
    }
    if matches!(mm, "srshr" | "urshr" | "srsra" | "ursra" | "sqshl" | "uqshl" | "sqshlu") && n == 3 && cx.op(2)?.ty == OP_IMM {
        let (es, nb) = shape(0)?; let (d, x) = (vr(0)?, vr(1)?); let k = imm(2)?;
        let sg = i32::from(mm.starts_with('s'));
        let e = match mm {
            "srshr" | "urshr" => format!("LSHL({es},{es},{sg},1,0,VGET({x},{es},i),{})", -k),
            "srsra" | "ursra" => format!("VGET({d},{es},i)+LSHL({es},{es},{sg},1,0,VGET({x},{es},i),{})", -k),
            _ => format!("LSHL({es},{es},{sg},0,{},VGET({x},{es},i),{k})", if mm == "sqshl" { 1 } else { 2 }),
        };
        return Ok(Some(out(d, es, nb, &e)));
    }
    // narrowing: (SQ|UQ)(R)SHR(U)N(2), SQXTN(2), SQXTUN(2), UQXTN(2): lanes of the source's es/2
    if matches!(base, "sqshrn" | "sqrshrn" | "sqshrun" | "sqrshrun" | "uqshrn" | "uqrshrn" | "sqxtn" | "sqxtun" | "uqxtn") {
        let (hs, _) = shape(0)?; let es = 2 * hs; let (d, x) = (vr(0)?, vr(1)?);
        let sg = i32::from(base.starts_with('s')); let sat = if base.starts_with("uq") || base.ends_with("un") { 2 } else { 1 };
        let k = if base.contains("shr") { imm(2)? } else { 0 };
        let rnd = i32::from(base.contains("rshr"));
        let v = format!("LSHL({es},{hs},{sg},{rnd},{sat},VGET({x},{es},i),{})", -k);
        if sca(0).is_some() { return Ok(Some(format!("{{u64 i=0;SETV64({d},({v})&0x{});}}", hx((1i128 << (8 * hs)) - 1)))); }
        let c = 8 / hs; let off = if two { 8 } else { 0 };
        let keep = if two { format!("memcpy(r_,VR[{d}],8);") } else { String::new() };
        return Ok(Some(format!("{{u8 r_[16]={{0}};{keep}for(int i=0;i<{c};i++){{u64 d_={v};memcpy(r_+{off}+i*{hs},&d_,{hs});}}memcpy(VR[{d}],r_,16);}}")));
    }
    // saturating doubling widening multiplies: SQDMULL, SQDMLAL, SQDMLSL (2: the upper halves; by element; scalar). The
    // product saturates, then the sum
    if matches!(base, "sqdmull" | "sqdmlal" | "sqdmlsl") {
        let (es, nb) = shape(0)?; let hs = es / 2; if !matches!(hs, 2 | 4) { return Err(()); }
        let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?); let off = if two { 8 / hs } else { 0 };
        let yi = if vi(2) >= 0 { vi(2).to_string() } else { format!("i+{off}") };
        let p = format!("SSAT(2*LEXT(VGET({x},{hs},i+{off}),{hs},1)*LEXT(VGET({y},{hs},{yi}),{hs},1),{es})");
        let e = match base { "sqdmull" => p, "sqdmlal" => format!("SSAT(LEXT(VGET({d},{es},i),{es},1)+LEXT({p},{es},1),{es})"),
                             _ => format!("SSAT(LEXT(VGET({d},{es},i),{es},1)-LEXT({p},{es},1),{es})") };
        return Ok(Some(out(d, es, nb, &e)));
    }
    if matches!(mm, "usqadd" | "suqadd" | "sqneg" | "sqabs") && n == 2 {
        let (es, nb) = shape(0)?; let (d, x) = (vr(0)?, vr(1)?);
        let (dv, xs, xu) = (format!("VGET({d},{es},i)"), format!("LEXT(VGET({x},{es},i),{es},1)"), format!("LEXT(VGET({x},{es},i),{es},0)"));
        let e = match mm { "usqadd" => format!("USAT(LEXT({dv},{es},0)+{xs},{es})"), "suqadd" => format!("SSAT(LEXT({dv},{es},1)+{xu},{es})"),
                           "sqneg" => format!("SSAT(-{xs},{es})"), _ => format!("SSAT({xs}<0?-{xs}:{xs},{es})") };
        return Ok(Some(out(d, es, nb, &e)));
    }
    // widening multiplies: SMLSL, UMLSL (SMULL, SMLAL above); by element too
    if matches!(base, "smlsl" | "umlsl") && isv(0) {
        let (es, _) = wid(0)?; let hs = es / 2; let off = if two { 8 / hs } else { 0 }; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let g = if base.starts_with('s') { "VGETS" } else { "VGET" };
        let yi = if vi(2) >= 0 { vi(2).to_string() } else { format!("i+{off}") };
        return Ok(Some(vgen(d, 16 / es, es, &format!("VGET({d},{es},i)-(u64)({g}({x},{hs},i+{off})*{g}({y},{hs},{yi}))"))));
    }
    // pairwise and across lanes
    if matches!(mm, "uaddlp" | "saddlp" | "uadalp" | "sadalp") {
        let (es, nb) = wid(0)?; let hs = es / 2; let (d, x) = (vr(0)?, vr(1)?); let g = if mm.starts_with('s') { "VGETS" } else { "VGET" };
        let acc = if mm.contains("dal") { format!("VGET({d},{es},i)+") } else { String::new() };
        return Ok(Some(vgen(d, nb / es, es, &format!("{acc}(u64)({g}({x},{hs},2*i)+{g}({x},{hs},2*i+1))"))));
    }
    if matches!(mm, "uaddlv" | "saddlv") {
        let (es, nb) = wid(1)?; let x = vr(1)?; let g = if mm.starts_with('s') { "VGETS" } else { "VGET" };
        return Ok(Some(format!("{{u64 s_=0;for(int i=0;i<{};i++)s_+=(u64){g}({x},{es},i);SETV64({},s_&0x{});}}", nb / es, vr(0)?, hx((1i128 << (16 * es)) - 1))));
    }
    let fop = |m: &str| -> Option<i32> { Some(match m { "faddp" => 0, "fmaxp" | "fmaxv" => 4, "fminp" | "fminv" => 5, "fmaxnmp" | "fmaxnmv" => 6, "fminnmp" | "fminnmv" => 7, _ => return None }) };
    if let Some(k) = fop(mm) {
        if mm.ends_with('v') {
            let (es, nb) = wid(1)?; if es != 4 || nb != 16 { return Err(()); } let x = vr(1)?;
            return Ok(Some(format!("SETV32({},(u32)LFOP({k},4,LFOP({k},4,VGET({x},4,0),VGET({x},4,1)),LFOP({k},4,VGET({x},4,2),VGET({x},4,3))));", vr(0)?)));
        }
        if !isv(0) {   // (scalar: the pair of Vn's two lanes)
            let es = sca(0).ok_or(())?; let x = vr(1)?; if es < 4 { return Err(()); }
            return Ok(Some(format!("SETV64({},LFOP({k},{es},VGET({x},{es},0),VGET({x},{es},1)));", vr(0)?)));
        }
        let (es, nb) = wid(0)?; let c = nb / es; let (x, y) = (vr(1)?, vr(2)?); if es < 4 { return Err(()); }
        return Ok(Some(format!("{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{int s_=i<{}?{x}:{y},j_=2*(i%{});u64 d_=LFOP({k},{es},VGET(s_,{es},j_),VGET(s_,{es},j_+1));memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{}],r_,16);}}", c / 2, c / 2, vr(0)?)));
    }
    // floating-point lanes: square root, estimates and their steps, conversions with a rounding or fixed point
    if matches!(mm, "fsqrt" | "frecpe" | "frsqrte" | "frecps" | "frsqrts") && (isv(0) || mm != "fsqrt" && sca(0).is_some_and(|e| e >= 4)) {
        let (es, nb) = shape(0)?; let d = vr(0)?; let x = vr(1)?; if es < 4 { return Err(()); }
        let l = format!("VGET({x},{es},i)");
        let e = match mm {
            "fsqrt" => if es == 4 { format!("FB32(FOP1S(__builtin_sqrtf(BF32((u32){l})),BF32((u32){l})))") } else { format!("FB64(FOP1D(__builtin_sqrt(BF64({l})),BF64({l})))") },
            "frecpe" | "frsqrte" => format!("LRECPE({es},{},{l})", i32::from(mm == "frsqrte")),
            _ => format!("LRSTEP({es},{},{l},VGET({},{es},i))", i32::from(mm == "frsqrts"), vr(2)?),
        };
        return Ok(Some(out(d, es, nb, &e)));
    }
    let cvt = |m: &str| -> Option<i32> { Some(match m { "fcvtns" | "fcvtnu" => 0, "fcvtps" | "fcvtpu" => 1, "fcvtms" | "fcvtmu" => 2, "fcvtzs" | "fcvtzu" => 3, "fcvtas" | "fcvtau" => 4, _ => return None }) };
    if let Some(k) = cvt(mm) {
        if !isv(0) && !(sca(0).is_some_and(|e| e >= 4) && sca(1) == sca(0) && k != 3) { return Ok(None); }   // (scalar: S or D to the same; FCVTZ* are one()'s)
        let (es, nb) = shape(0)?; if es < 4 { return Err(()); } let x = vr(1)?;
        let fb = if n > 2 { imm(2)? } else { 0 }; let sc = if fb > 0 { format!("*{}", pyrepr(2f64.powi(fb as i32))) } else { String::new() };
        let v = if es == 4 { format!("((double)BF32((u32)VGET({x},4,i)){sc})") } else { format!("(BF64(VGET({x},8,i)){sc})") };
        return Ok(Some(out(vr(0)?, es, nb, &format!("FCVTI({k},{v},{},{})", 8 * es, i32::from(mm.ends_with('s'))))));
    }
    if matches!(mm, "scvtf" | "ucvtf") && isv(0) && n == 3 {
        let (es, nb) = wid(0)?; if es < 4 { return Err(()); } let x = vr(1)?; let fb = imm(2)?;
        let p = pyrepr(2f64.powi(fb as i32)); let l = format!("VGET({x},{es},i)");
        let e = match (mm, es) { ("scvtf", 8) => format!("FB64((double)(i64){l}/{p})"), ("ucvtf", 8) => format!("FB64((double){l}/{p})"),
                                 ("scvtf", _) => format!("FB32((float)((double)(i32){l}/{p}))"), _ => format!("FB32((float)((double)(u32){l}/{p}))") };
        return Ok(Some(out(vr(0)?, es, nb, &e)));
    }
    // FEAT_FCMA: FCMLA (by element too), FCADD, on pairs of lanes
    if matches!(mm, "fcmla" | "fcadd") && isv(0) {
        let (es, nb) = wid(0)?; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?); let p = nb / es / 2;
        let rot = (imm(n - 1)? / 90) as i32;
        let (m0, m1) = if vi(2) >= 0 { (format!("{}", 2 * vi(2)), format!("{}", 2 * vi(2) + 1)) } else { ("2*e".into(), "2*e+1".into()) };
        let call = if mm == "fcmla" { format!("LFCMLA({es},{rot},VGET({d},{es},2*e),VGET({d},{es},2*e+1),VGET({x},{es},2*e),VGET({x},{es},2*e+1),VGET({y},{es},{m0}),VGET({y},{es},{m1}),&a_,&b_)") }
                   else { format!("LFCADD({es},{rot},VGET({x},{es},2*e),VGET({x},{es},2*e+1),VGET({y},{es},{m0}),VGET({y},{es},{m1}),&a_,&b_)") };
        return Ok(Some(format!("{{u8 r_[16]={{0}};for(int e=0;e<{p};e++){{u64 a_,b_;{call};memcpy(r_+2*e*{es},&a_,{es});memcpy(r_+(2*e+1)*{es},&b_,{es});}}memcpy(VR[{d}],r_,16);}}")));
    }
    // FEAT_FHM: FMLAL, FMLSL (2: the upper halves), by element too
    if matches!(base, "fmlal" | "fmlsl") && isv(0) {
        let (_, nb) = wid(0)?; let c = nb / 4; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?); let off = if two { c } else { 0 };
        let neg = if base == "fmlsl" { "^0x8000" } else { "" };
        let mi = if vi(2) >= 0 { vi(2).to_string() } else { format!("i+{off}") };
        return Ok(Some(vgen(d, c, 4, &format!("LFMLAL(VGET({d},4,i),VGET({x},2,i+{off}){neg},VGET({y},2,{mi}))"))));
    }
    // FEAT_FRINTTS: FRINT32Z, FRINT32X, FRINT64Z, FRINT64X
    if let Some(rest) = mm.strip_prefix("frint").filter(|r| matches!(*r, "32z" | "32x" | "64z" | "64x")) {
        let (es, nb) = shape(0)?; if es < 4 { return Err(()); }
        let (bits, k) = (&rest[..2], if rest.ends_with('z') { 3 } else { 0 });
        return Ok(Some(out(vr(0)?, es, nb, &format!("LRINTN({es},{k},{bits},VGET({},{es},i))", vr(1)?))));
    }
    // I8MM: USDOT, SUDOT (by element), SMMLA, UMMLA, USMMLA
    if matches!(mm, "usdot" | "sudot") && isv(0) {
        let nb = wid(0)?.1; let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let (tx, ty) = if mm == "usdot" { ("u8", "i8") } else { ("i8", "u8") };
        let yoff = if vi(2) >= 0 { format!("{}", 4 * vi(2)) } else { "4*i".into() };
        return Ok(Some(format!("{{u8 r_[16]={{0}};for(int i=0;i<{};i++){{u32 s_;memcpy(&s_,VR[{d}]+4*i,4);for(int k=0;k<4;k++)s_+=(u32)((i32)({tx})VR[{x}][4*i+k]*(i32)({ty})VR[{y}][{yoff}+k]);memcpy(r_+4*i,&s_,4);}}memcpy(VR[{d}],r_,16);}}", nb / 4)));
    }
    if matches!(mm, "smmla" | "ummla" | "usmmla") {
        let (d, x, y) = (vr(0)?, vr(1)?, vr(2)?);
        let (tx, ty) = match mm { "smmla" => ("i8", "i8"), "ummla" => ("u8", "u8"), _ => ("u8", "i8") };
        return Ok(Some(format!("{{u8 r_[16];memcpy(r_,VR[{d}],16);for(int i=0;i<2;i++)for(int j=0;j<2;j++){{u32 s_;memcpy(&s_,r_+4*(2*i+j),4);for(int k=0;k<8;k++)s_+=(u32)((i32)({tx})VR[{x}][8*i+k]*(i32)({ty})VR[{y}][8*j+k]);memcpy(r_+4*(2*i+j),&s_,4);}}memcpy(VR[{d}],r_,16);}}")));
    }
    Ok(None)
}
// ---- half precision: FEAT_FP16's scalar forms, and FCVT, FMOV to and from a half (the helpers: rt/linux-a64/a64.h).
// Ok(None) when the instruction is not one of them.
fn half(cx: &Cx, mm: &str) -> R<Option<String>> {
    let isr = |k: usize, c: &str| -> bool { cx.op(k).ok().filter(|o| o.ty == OP_REG).and_then(|o| ch0(&rname(o.reg)).ok()).is_some_and(|x| c.contains(x)) };
    let (h0, h1) = (isr(0, "h"), isr(1, "h"));
    if !(h0 || h1) || !(mm.starts_with('f') || matches!(mm, "scvtf" | "ucvtf")) { return Ok(None); }
    let vr = |k: usize| cx.vr(k);
    let fbits = || -> R<i64> { Ok(if cx.ops.len() > 2 && cx.op(2)?.ty == OP_IMM { let f = cx.op(2)?.imm; if !(1..=64).contains(&f) { return Err(()); } f } else { 0 }) };
    let s = match mm {
        "fmov" if h0 && cx.op(1)?.ty == OP_FP => format!("SETH({},0x{:x});", vr(0)?, half_bits(cx.op(1)?.fp)?),
        "fmov" if h0 && h1 => format!("SETH({},HB({}));", vr(0)?, vr(1)?),
        "fmov" if h0 && isr(1, "wx") => format!("SETH({},(u16){});", vr(0)?, rr(&cx.rn(1)?)?),
        "fmov" if h1 && isr(0, "wx") => setr(&cx.rn(0)?, &format!("HB({})", vr(1)?))?,
        "fadd" | "fsub" | "fmul" | "fdiv" if h0 && h1 && isr(2, "h") => {
            let op = match mm { "fadd" => "+", "fsub" => "-", "fmul" => "*", _ => "/" };
            format!("{{u16 a_=HB({}),b_=HB({});SETH({},HOP2(H2F(a_){op}H2F(b_),a_,b_));}}", vr(1)?, vr(2)?, vr(0)?)
        }
        // (FNMUL and FABD: FPNeg and FPAbs of the product and the difference, a NaN's sign too)
        "fnmul" | "fabd" if h0 && h1 && isr(2, "h") => {
            let (op, f) = if mm == "fnmul" { ("*", "^0x8000") } else { ("-", "&0x7fff") };
            format!("{{u16 a_=HB({}),b_=HB({});SETH({},HOP2(H2F(a_){op}H2F(b_),a_,b_){f});}}", vr(1)?, vr(2)?, vr(0)?)
        }
        "fmax" | "fmin" | "fmaxnm" | "fminnm" if h0 && h1 && isr(2, "h") => {
            let k = match mm { "fmax" => 4, "fmin" => 5, "fmaxnm" => 6, _ => 7 };
            format!("SETH({},(u16)FMM({k},2,HB({}),HB({})));", vr(0)?, vr(1)?, vr(2)?)
        }
        "fccmp" | "fccmpe" if h0 && h1 => format!("if({})FCMP(H2D(HB({})),H2D(HB({})));else NZCVI({});", ccs(cx.ins.cc), vr(0)?, vr(1)?, cx.op(2)?.imm),
        "fcvtns" | "fcvtnu" | "fcvtps" | "fcvtpu" | "fcvtms" | "fcvtmu" | "fcvtas" | "fcvtau" if h1 && isr(0, "wx") && cx.ops.len() == 2 => {
            let k = match &mm[..5] { "fcvtn" => 0, "fcvtp" => 1, "fcvtm" => 2, _ => 4 };
            setr(&cx.rn(0)?, &format!("FCVTI({k},H2D(HB({})),{},{})", vr(1)?, if isr(0, "x") { 64 } else { 32 }, i32::from(mm.ends_with('s'))))?
        }
        "fabs" if h0 && h1 => format!("SETH({},HB({})&0x7fff);", vr(0)?, vr(1)?),
        "fneg" if h0 && h1 => format!("SETH({},HB({})^0x8000);", vr(0)?, vr(1)?),
        "fsqrt" | "frintm" | "frintp" | "frintz" | "frinta" | "frintn" | "frintx" | "frinti" if h0 && h1 => {
            let f = match mm { "fsqrt" => "sqrt", "frintm" => "floor", "frintp" => "ceil", "frintz" => "trunc", "frinta" => "round", "frintn" => "roundeven", "frintx" => "rint", _ => "nearbyint" };
            format!("{{u16 a_=HB({});SETH({},HOP1(__builtin_{f}f(H2F(a_)),a_));}}", vr(1)?, vr(0)?)
        }
        "fcmp" | "fcmpe" if h0 => {
            let b = if cx.op(1)?.ty == OP_FP { "0.0".to_string() } else if h1 { format!("H2D(HB({}))", vr(1)?) } else { return Err(()) };
            format!("FCMP(H2D(HB({})),{b});", vr(0)?)
        }
        "fcsel" if h0 && h1 => format!("SETH({},{}?HB({}):HB({}));", vr(0)?, ccs(cx.ins.cc), vr(1)?, vr(2)?),
        // (FPMulAdd(addend, op1, op2) with the operands negated, as for single and double)
        "fmadd" | "fmsub" | "fnmadd" | "fnmsub" if h0 => {
            let (na, nn) = match mm { "fmadd" => ("", ""), "fmsub" => ("", "^0x8000"), "fnmadd" => ("^0x8000", "^0x8000"), _ => ("^0x8000", "") };
            format!("SETH({},HFMA(HB({}){na},HB({}){nn},HB({})));", vr(0)?, vr(3)?, vr(1)?, vr(2)?)
        }
        "fcvt" if h1 && isr(0, "s") => format!("SETS({},FCVTSH(HB({})));", vr(0)?, vr(1)?),
        "fcvt" if h1 && isr(0, "d") => format!("SETD({},FCVTDH(HB({})));", vr(0)?, vr(1)?),
        "fcvt" if h0 && isr(1, "s") => format!("SETH({},F2H(FS({})));", vr(0)?, vr(1)?),
        "fcvt" if h0 && isr(1, "d") => format!("SETH({},D2H(FD({})));", vr(0)?, vr(1)?),
        "fcvtzs" | "fcvtzu" if h1 && isr(0, "wx") => {
            let fb = fbits()?; let x = if fb > 0 { format!("(H2D(HB({}))*{})", vr(1)?, pyrepr(2f64.powi(fb as i32))) } else { format!("H2D(HB({}))", vr(1)?) };
            let w = if isr(0, "x") { 64 } else { 32 };
            setr(&cx.rn(0)?, &format!("FCVTZ{}{w}({x})", if mm == "fcvtzu" { "U" } else { "S" }))?
        }
        "scvtf" | "ucvtf" if h0 && isr(1, "wx") => {
            let n = rr(&cx.rn(1)?)?; let fb = fbits()?;
            let (neg, mag) = if mm == "ucvtf" { ("0".to_string(), format!("(u64){n}")) }
                else { let t = if isr(1, "x") { "i64" } else { "i32" }; (format!("(({t}){n}<0)"), format!("(({t}){n}<0?0-(u64)({t}){n}:(u64)({t}){n})")) };
            format!("SETH({},HRND({neg},{mag},{}));", vr(0)?, -fb)
        }
        _ => return Err(()),
    };
    Ok(Some(s))
}
// ---- FEAT_FP16's AdvSIMD forms: lanes of .4h and .8h, and the scalar forms of a half only AdvSIMD has (FMULX, the
// compares, the estimates, a conversion between a half and a 16-bit integer, by element) ----
fn fp16v(cx: &Cx, mm: &str) -> R<Option<String>> {
    let reg = |k: usize| -> Option<char> { cx.op(k).ok().filter(|o| o.ty == OP_REG).and_then(|o| ch0(&rname(o.reg)).ok()) };
    let n = cx.ops.len();
    let vh = |k: usize| -> bool { reg(k) == Some('v') && cx.op(k).ok().and_then(|o| vas(o.vas).ok()).is_some_and(|v| v.0 == 2) };
    let vr = |k: usize| cx.vr(k);
    let vi = |k: usize| cx.op(k).map(|o| o.vi as i64).unwrap_or(-1);
    let byel = n > 2 && vi(2) >= 0;
    let scalar_only = matches!(mm, "fmulx" | "fcmeq" | "fcmge" | "fcmgt" | "fcmle" | "fcmlt" | "facge" | "facgt" | "frecps" | "frsqrts" | "frecpe" | "frsqrte" | "frecpx")
        || (mm.starts_with("fcvt") && reg(1) == Some('h')) || (matches!(mm, "scvtf" | "ucvtf") && reg(1) == Some('h'))
        || (matches!(mm, "fmul" | "fmla" | "fmls") && byel);
    let (d, c) = if vh(0) { (vr(0)?, vas(cx.op(0)?.vas)?.1 / 2) } else if reg(0) == Some('h') && (scalar_only || (n == 2 && (vh(1) || cx.op(1)?.vas == 7))) { (vr(0)?, 1) } else { return Ok(None) };
    if !mm.starts_with('f') && !matches!(mm, "scvtf" | "ucvtf") { return Ok(None); }
    let src = |k: usize| -> R<String> { Ok(format!("VGET({},2,{})", vr(k)?, if vi(k) >= 0 { vi(k).to_string() } else { "i".into() })) };
    let imm = |k: usize| -> R<Option<i64>> { Ok(cx.ops.get(k).filter(|o| o.ty == OP_IMM).map(|o| o.imm)) };
    let lop = |m: &str| -> Option<i32> { Some(match m { "fadd" => 0, "fsub" => 1, "fmul" => 2, "fdiv" => 3, "fmax" => 4, "fmin" => 5, "fmaxnm" => 6, "fminnm" => 7, "fabd" => 8, "fmulx" => 10, _ => return None }) };
    let red = |m: &str| -> Option<i32> { Some(match m { "faddp" => 0, "fmaxp" | "fmaxv" => 4, "fminp" | "fminv" => 5, "fmaxnmp" | "fmaxnmv" => 6, "fminnmp" | "fminnmv" => 7, _ => return None }) };
    // across lanes (FMAXV and the rest: a pairwise tree), a pair of a .2h, and the pairwise vector forms
    if let Some(k) = red(mm) {
        if c == 1 {
            let (x, l) = (vr(1)?, if cx.op(1)?.vas == 7 { 2 } else { vas(cx.op(1)?.vas)?.1 / 2 });   // (7: Capstone's .2h)
            fn tree(k: i32, x: i64, lo: i64, m: i64) -> String { if m == 1 { format!("VGET({x},2,{lo})") } else { format!("HLOP({k},{},{})", tree(k, x, lo, m / 2), tree(k, x, lo + m / 2, m / 2)) } }
            return Ok(Some(vgen(d, 1, 2, &tree(k, x, 0, l))));
        }
        let (x, y) = (vr(1)?, vr(2)?);
        return Ok(Some(format!("{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{int s_=i<{}?{x}:{y},j_=2*(i%{});u64 d_=HLOP({k},VGET(s_,2,j_),VGET(s_,2,j_+1));memcpy(r_+i*2,&d_,2);}}memcpy(VR[{d}],r_,16);}}", c / 2, c / 2)));
    }
    if mm == "fmov" && n == 2 && cx.op(1)?.ty == OP_FP { return Ok(Some(vgen(d, c, 2, &format!("0x{:x}", half_bits(cx.op(1)?.fp)?)))); }
    let a1 = src(1)?;
    let e = match mm {
        _ if lop(mm).is_some() && n == 3 => format!("HLOP({},{a1},{})", lop(mm).unwrap(), src(2)?),
        "fmla" | "fmls" => format!("HFMA((u16)VGET({d},2,i),(u16){a1}{},(u16){})", if mm == "fmls" { "^0x8000" } else { "" }, src(2)?),
        "fcmeq" | "fcmge" | "fcmgt" | "fcmle" | "fcmlt" | "facge" | "facgt" => {
            let k = match mm { "fcmeq" => 0, "fcmge" => 1, "fcmgt" => 2, "fcmle" => 3, "fcmlt" => 4, "facge" => 5, _ => 6 };
            let b = if cx.ops.get(2).is_some_and(|o| o.ty == OP_FP || o.ty == OP_IMM) { "0".to_string() } else { src(2)? };
            format!("LFCM({k},2,{a1},{b})")
        }
        "fsqrt" => format!("HOP1(__builtin_sqrtf(H2F((u16){a1})),(u16){a1})"),
        "frintn" | "frintp" | "frintm" | "frintz" | "frinta" | "frintx" | "frinti" => {
            let k = match mm { "frintn" => 0, "frintp" => 1, "frintm" => 2, "frintz" => 3, "frinta" => 4, "frintx" => 5, _ => 6 };
            format!("LRINT({k},2,{a1})")
        }
        "frecpe" | "frsqrte" => format!("LRECPE(2,{},{a1})", i32::from(mm == "frsqrte")),
        "frecps" | "frsqrts" => format!("LRSTEP(2,{},{a1},{})", i32::from(mm == "frsqrts"), src(2)?),
        "frecpx" => format!("HRECPX({a1})"),
        _ if mm.starts_with("fcvt") && mm.len() == 6 && "npmza".contains(&mm[4..5]) && "su".contains(&mm[5..6]) => {
            let k = match &mm[4..5] { "n" => 0, "p" => 1, "m" => 2, "z" => 3, _ => 4 };
            let fb = imm(2)?.unwrap_or(0); if !(0..=16).contains(&fb) { return Err(()); }
            format!("FCVTI({k},H2D((u16){a1})*{},16,{})", pyrepr(2f64.powi(fb as i32)), i32::from(mm.ends_with('s')))
        }
        "scvtf" | "ucvtf" => {
            let fb = imm(2)?.unwrap_or(0); if !(0..=16).contains(&fb) { return Err(()); }
            if mm == "scvtf" { format!("HRND((i16){a1}<0,(u64)((i16){a1}<0?-(i32)(i16){a1}:(i32)(i16){a1}),{})", -fb) } else { format!("HRND(0,(u64)(u16){a1},{})", -fb) }
        }
        _ => return Ok(None),
    };
    Ok(Some(vgen(d, c, 2, &e)))
}
// re.search(r'v\d+\.([bhsd])\[', op_str).group(1)
fn find_lane(s: &str) -> Option<char> {
    let b = s.as_bytes();
    for i in 0..b.len() {
        if b[i] != b'v' { continue; }
        let mut j = i + 1;
        while j < b.len() && b[j].is_ascii_digit() { j += 1; }
        if j == i + 1 || j + 2 >= b.len() || b[j] != b'.' { continue; }
        if matches!(b[j + 1], b'b' | b'h' | b's' | b'd') && b[j + 2] == b'[' { return Some(b[j + 1] as char); }
    }
    None
}

struct Elf { entry: u64, phoff: u64, phentsize: u16, phnum: u16, loads: Vec<(u64, Vec<u8>, u64, u32)>, code: Vec<(u64, u64)> }
fn u16le(d: &[u8], o: usize) -> u16 { u16::from_le_bytes(d[o..o + 2].try_into().unwrap()) }
fn u32le(d: &[u8], o: usize) -> u32 { u32::from_le_bytes(d[o..o + 4].try_into().unwrap()) }
fn u64le(d: &[u8], o: usize) -> u64 { u64::from_le_bytes(d[o..o + 8].try_into().unwrap()) }
pub fn is_aarch64_elf(d: &[u8]) -> bool { d.len() > 20 && &d[..4] == b"\x7fELF" && d[4] == 2 && u16le(d, 18) == 183 }
fn parse_elf(d: &[u8]) -> Result<Elf, String> {
    if !is_aarch64_elf(d) { return Err("not an aarch64 ELF64".into()); }
    let (entry, phoff, phentsize, phnum) = (u64le(d, 24), u64le(d, 32), u16le(d, 54), u16le(d, 56));
    let mut loads = Vec::new();
    for i in 0..phnum as usize {
        let o = phoff as usize + i * phentsize as usize;
        let (t, fl, off, va, fs, ms) = (u32le(d, o), u32le(d, o + 4), u64le(d, o + 8) as usize, u64le(d, o + 16), u64le(d, o + 32) as usize, u64le(d, o + 40));
        if t == 1 { let end = (off + fs).min(d.len()); loads.push((va, d[off.min(end)..end].to_vec(), ms, fl)); }
    }
    let mut code = Vec::new();
    let shoff = u64le(d, 0x28) as usize; let (shentsize, shnum) = (u16le(d, 0x3a) as usize, u16le(d, 0x3c) as usize);
    if shoff != 0 && shnum != 0 && shoff + shnum * shentsize <= d.len() {
        for i in 0..shnum {
            let o = shoff + i * shentsize;
            let (ty, fl, addr, size) = (u32le(d, o + 4), u64le(d, o + 8), u64le(d, o + 16), u64le(d, o + 32));
            if ty == 1 && fl & 4 != 0 && size != 0 { code.push((addr, size)); }
        }
    }
    Ok(Elf { entry, phoff, phentsize, phnum, loads, code })
}

pub struct Output { pub header: String, pub main: String, pub chunks: Vec<String> }

fn cs_init() -> Result<(), String> {
    unsafe {
        if CSH == 0 {
            let mut h: cs::csh = 0;
            if cs::cs_open(cs::cs_arch::CS_ARCH_ARM64, cs::cs_mode::CS_MODE_ARM, &mut h) != cs::cs_err::CS_ERR_OK { return Err("capstone: cs_open failed".into()); }
            cs::cs_option(h, cs::cs_opt_type::CS_OPT_DETAIL, cs::cs_opt_value::CS_OPT_ON as usize);
            CSH = h;
        }
    }
    Ok(())
}

// ---- MTE as on a CPU whose tag access is off (SCTLR_EL1.ATA0 0, as a Linux process has until it asks for MTE; the
// counterpart of pointer authentication with its keys off): a tag reads and is generated as 0 (IRG, ADDG, SUBG, LDG),
// a tag store does nothing (STG, ST2G, STGP's tag, DC GVA), the zeroing stores still zero their 16 or 32 bytes (STZG,
// STZ2G, DC GZVA); SUBP, SUBPS and GMI on the addresses' 56 bits and their tags ----
const TAGLESS: &str = "0xf0ffffffffffffffULL";
fn mte(cx: &Cx, mm: &str) -> R<Option<String>> {
    let rn = |k: usize| cx.rn(k);
    let sx56 = |e: String| format!("((u64)((i64)(({e})<<8)>>8))");
    Ok(Some(match mm {
        "irg" => setr(&rn(0)?, &format!("({}&{TAGLESS})", rr(&rn(1)?)?))?,
        "addg" | "subg" => setr(&rn(0)?, &format!("(({}{}(u64){})&{TAGLESS})", rr(&rn(1)?)?, if mm == "addg" { "+" } else { "-" }, cx.op(2)?.imm))?,
        "gmi" => setr(&rn(0)?, &format!("({}|(1ULL<<(({}>>56)&15)))", rr(&rn(2)?)?, rr(&rn(1)?)?))?,
        "subp" => setr(&rn(0)?, &format!("({}-{})", sx56(rr(&rn(1)?)?), sx56(rr(&rn(2)?)?)))?,
        "subps" | "cmpp" => {
            let (d, x, y) = if mm == "cmpp" { (Some("xzr".to_string()), rn(0)?, rn(1)?) } else { (rn(0)?, rn(1)?, rn(2)?) };
            setr(&d, &format!("ADDC64({},~{},1)", sx56(rr(&x)?), sx56(rr(&y)?)))?
        }
        "ldg" => { let t = rn(0)?; setr(&t, &format!("({}&{TAGLESS})", rr(&t)?))? }
        "stg" | "stzg" | "st2g" | "stz2g" => {
            let m = cx.op(1)?; if m.ty != OP_MEM { return Err(()); }
            let b = rr(&rname(m.base))?;
            let post = cx.ops.len() > 2;
            let a = if post { b.clone() } else { format!("({b}+(u64){}LL)", m.disp) };
            let n = if mm.contains('2') { 4 } else { 2 };
            let z = if mm.starts_with("stz") { (0..n).map(|k| format!("ST(u64,a_+{},0ULL);", 8 * k)).collect::<String>() } else { String::new() };
            let wb = if post { format!("{}=a_+(u64){}LL;", if b == "SP" { "SP".to_string() } else { b.clone() }, cx.op(2)?.imm) } else if cx.ins.wb { format!("{b}=a_;") } else { String::new() };
            format!("{{u64 a_={a};{z}{wb}}}")
        }
        "dc" if cx.ins.op_str.starts_with("gva,") => ";".into(),
        "dc" if cx.ins.op_str.starts_with("gzva,") => format!("memset(G+(u32)({}&~63ULL),0,64);", rr(&rname(cx.ops.last().ok_or(())?.reg))?),
        _ => return Ok(None),
    }))
}
// STGP (which Capstone 5 does not decode): STP of two X registers, and a tag store that does nothing (mte above)
fn raw(w: u32, a: u64) -> Option<String> {
    let _ = a;
    let kind = match w & 0xffc0_0000 { 0x6880_0000 => 1, 0x6980_0000 => 2, 0x6900_0000 => 0, _ => return None };   // post, pre, offset
    let imm = sx(((w >> 15) & 0x7f) as i64, 7) * 16;
    let (t2, n, t) = ((w >> 10) & 31, (w >> 5) & 31, w & 31);
    let x = |r: u32| if r == 31 { "0ULL".to_string() } else { format!("X[{r}]") };
    let b = if n == 31 { "SP".to_string() } else { format!("X[{n}]") };
    let a_ = if kind == 1 { b.clone() } else { format!("({b}+(u64){imm}LL)") };
    let wb = match kind { 1 => format!("{b}=a_+(u64){imm}LL;"), 2 => format!("{b}=a_;"), _ => String::new() };
    Some(format!("{{u64 a_={a_};ST(u64,a_,{});ST(u64,a_+8,{});{wb}}}", x(t), x(t2)))
}
/// For a2c/difftest.py (`lifter --a64-one <in> -`): each input line `<hex address> <hex instruction word>`
/// becomes one output line, the C this front end writes for that one instruction outside any chunk (so a
/// branch is `return <target>;`), or `UNSUP` where it would write a "not translated" trap.
pub fn one_lines(input: &str) -> Result<String, String> {
    cs_init()?;
    let labels = HashSet::new();
    let mut out = String::new();
    for l in input.lines() {
        let mut f = l.split_whitespace();
        let (Some(a), Some(w)) = (f.next(), f.next()) else { continue };
        let a = u64::from_str_radix(a, 16).map_err(|e| e.to_string())?;
        let w = u32::from_str_radix(w, 16).map_err(|e| e.to_string())?;
        let c = match disasm1(&w.to_le_bytes(), a) {
            Some(ins) => { let mut cx = Cx { ins: &ins, ops: ins.ops.clone(), labels: &labels, cur: (0, 0) }; one(&mut cx, &ins.m, a, a + 4).ok() }
            None => raw(w, a),
        };
        out += c.as_deref().unwrap_or("UNSUP");
        out.push('\n');
    }
    Ok(out)
}

pub fn translate(data: &[u8], rt_header: &str, prog_header: &str) -> Result<Output, String> {
    START.get_or_init(std::time::Instant::now);
    let e = parse_elf(data)?;
    cs_init()?;
    // decode every word of the executable sections (or segments, without section headers)
    let mut code: HashMap<u64, Option<Ins>> = HashMap::new();
    for (va, b, _ms, fl) in &e.loads {
        if fl & 1 == 0 { continue; }
        let mut off = 0usize;
        while off + 3 < b.len() {
            let a = va + off as u64;
            if e.code.is_empty() || e.code.iter().any(|&(cv, cs_)| cv <= a && a < cv + cs_) { code.insert(a, disasm1(&b[off..off + 4], a)); }
            off += 4;
        }
    }
    if code.is_empty() { return Err("no code".into()); }
    let lo = *code.keys().min().unwrap(); let hi = *code.keys().max().unwrap() + 4;
    let incode = |a: i128| a >= lo as i128 && a < hi as i128 && a % 4 == 0 && matches!(code.get(&(a as u64)), Some(Some(_)));
    let rdn = |a: i128, n: usize, signed: bool| -> Option<i128> {
        for (va, b, _, _) in &e.loads {
            if *va as i128 <= a && a + n as i128 <= *va as i128 + b.len() as i128 {
                let o = (a - *va as i128) as usize; let mut v: u64 = 0;
                for k in 0..n { v |= (b[o + k] as u64) << (8 * k); }
                if signed && n < 8 && v >> (8 * n - 1) & 1 == 1 { return Some(v as i128 - (1i128 << (8 * n))); }
                if signed && n == 8 { return Some(v as i64 as i128); }
                return Some(v as i128);
            }
        }
        None
    };
    let mut labels: HashSet<u64> = HashSet::new();
    let mut disp: BTreeSet<u64> = [e.entry].into(); let mut funcs: BTreeSet<u64> = [e.entry].into();
    let mut pconst: BTreeSet<u64> = BTreeSet::new(); let mut jtb: HashSet<Option<i128>> = HashSet::new();
    let mut pages: HashMap<N, u64> = HashMap::new();
    let mut order: Vec<u64> = code.keys().copied().collect(); order.sort();
    let pos: HashMap<u64, usize> = order.iter().enumerate().map(|(k, &x)| (x, k)).collect();
    let (mut jt_tables, mut jt_ok, mut jt_fail) = (0, 0, Vec::<u64>::new());
    let get = |k: usize| -> Option<&Ins> { code.get(&order[k]).and_then(|x| x.as_ref()) };
    fn const_before<'a>(get: &dyn Fn(usize) -> Option<&'a Ins>, i: usize, r0: N, depth: u32, lenient: bool) -> Option<i128> {
        let mut add: i128 = 0; let mut r = r0;
        let lo = i.saturating_sub(3000).max(0);
        let mut k = i as i64 - 1;
        while k > lo as i64 {
            let ku = k as usize; k -= 1;
            let Some(c2) = get(ku) else { continue };
            if c2.ops.is_empty() || c2.ops[0].ty != OP_REG { continue; }
            if depth == 0 && c2.m == "ldr" && rname(c2.ops[0].reg) == r && c2.ops.len() == 2 && c2.ops[1].ty == OP_MEM
                && rname(c2.ops[1].base).as_deref() == Some("sp") && !c2.wb {
                let off = c2.ops[1].disp as i128;
                let lo2 = ku.saturating_sub(3000);
                let mut q = ku as i64 - 1;
                while q > lo2 as i64 {
                    let qu = q as usize; q -= 1;
                    let Some(c3) = get(qu) else { continue };
                    if !matches!(c3.m.as_str(), "str" | "stp") || c3.ops.last().map(|o| o.ty) != Some(OP_MEM) { continue; }
                    let mm = c3.ops.last().unwrap();
                    if rname(mm.base).as_deref() != Some("sp") || c3.wb { continue; }
                    for (n_, o3) in c3.ops[..c3.ops.len() - 1].iter().enumerate() {
                        if mm.disp as i128 + 8 * n_ as i128 == off {
                            let v = const_before(get, qu, rname(o3.reg), 1, false);
                            return v.map(|v| v + add);
                        }
                    }
                }
                return None;
            }
            if rname(c2.ops[0].reg) != r || matches!(c2.m.as_str(), "str" | "strb" | "strh" | "stp" | "stur" | "cmp" | "cmn" | "tst" | "cbz" | "cbnz" | "tbz" | "tbnz" | "blr" | "br" | "ret") { continue; }
            if c2.m == "adrp" { return Some((adrp_target(c2) as i128 + add) & M64); }
            if c2.m == "adr" { return Some(c2.ops.get(1)?.imm as i128 + add); }
            if c2.m == "add" && c2.ops.len() == 3 && c2.ops[2].ty == OP_IMM && c2.ops[1].ty == OP_REG {
                add += (c2.ops[2].imm as i128) << (if c2.ops[2].st != 0 { c2.ops[2].sv } else { 0 });
                r = rname(c2.ops[1].reg); continue;
            }
            if lenient { continue; }
            return None;
        }
        None
    }
    let is_b = |m: &str| matches!(m, "b" | "bl" | "cbz" | "cbnz" | "tbz" | "tbnz") || m.starts_with("b.");
    for (i, &a) in order.iter().enumerate() {
        let Some(ins) = code[&a].as_ref() else { continue };
        let m = ins.m.as_str(); let ops = &ins.ops;
        if m == "adr" && incode(ops[1].imm as i128) { disp.insert(ops[1].imm as u64); }
        if m == "adrp" { pages.insert(rname(ops[0].reg), adrp_target(ins)); }
        else if m == "add" && ops.len() == 3 && ops[2].ty == OP_IMM && ops[1].ty == OP_REG && pages.contains_key(&rname(ops[1].reg)) {
            let t = pages[&rname(ops[1].reg)] as i128 + ((ops[2].imm as i128) << (if ops[2].st != 0 { ops[2].sv } else { 0 }));
            if incode(t) { disp.insert(t as u64); pconst.insert(t as u64); }
        }
        if is_b(m) {
            let t = ops.last().unwrap().imm as u64; labels.insert(t);
            if m == "bl" { disp.insert(t); funcs.insert(t); }
        }
        if matches!(m, "bl" | "blr") { labels.insert(a + 4); }
        if m == "br" {
            jt_tables += 1;
            let win: Vec<Option<&Ins>> = (i.saturating_sub(12)..i).map(get).collect();
            let reg = rname(ops[0].reg);
            let add_ = win.iter().rev().flatten().find(|c2| c2.m == "add" && c2.ops.len() == 3 && c2.ops[0].ty == OP_REG && rname(c2.ops[0].reg) == reg && c2.ops[2].ty == OP_REG).copied();
            let Some(add_) = add_ else { continue };
            let o2 = &add_.ops[2]; let ereg = regnum(&rname(o2.reg)).ok();
            let scale: i128 = 1i128 << (if o2.st != 0 { o2.sv } else { 0 });
            let mut sgn = matches!(o2.ext, EXT_SXTB | EXT_SXTH | EXT_SXTW);
            let base = const_before(&get, pos[&add_.addr], rname(add_.ops[1].reg), 0, false);
            jtb.insert(base);
            let l2 = win.iter().rev().flatten().find(|c2| matches!(c2.m.as_str(), "ldrb" | "ldrh" | "ldrsw" | "ldr" | "ldrsb" | "ldrsh")
                && c2.ops[0].ty == OP_REG && c2.ops[1].ty == OP_MEM && regnum(&rname(c2.ops[0].reg)).ok() == ereg).copied();
            let (Some(l2), Some(base)) = (l2, base) else { jt_fail.push(a); continue };
            let mut tb = const_before(&get, pos[&l2.addr], rname(l2.ops[1].base), 0, false);
            let sz = match l2.m.as_str() { "ldrb" | "ldrsb" => 1, "ldrh" | "ldrsh" => 2, _ => 4 };
            sgn = sgn || matches!(l2.m.as_str(), "ldrsb" | "ldrsh" | "ldrsw");
            let mut bound: Option<i128> = None;
            let mut k = i as i64 - 1;
            while k > i.saturating_sub(16) as i64 {
                if let Some(c2) = get(k as usize) { if c2.m == "cmp" && c2.ops[1].ty == OP_IMM { bound = Some(c2.ops[1].imm as i128 + 1); break; } }
                k -= 1;
            }
            if tb.is_none() { tb = const_before(&get, pos[&l2.addr], rname(l2.ops[1].base), 0, true); }
            let Some(tb) = tb else { jt_fail.push(a); continue };
            let nb = match bound { Some(b) if b != 0 => b, _ => 256 };
            let mut k = 0i128;
            while k < nb {
                let Some(v) = rdn(tb + k * sz, sz as usize, sgn) else { break };
                let t = (base + v * scale) & M64;
                if !incode(t) { if bound.unwrap_or(0) != 0 { jt_fail.push(a); } break; }
                disp.insert(t as u64);
                k += 1;
            }
            if jt_fail.last() != Some(&a) { jt_ok += 1; }
            continue;
        }
    }
    for (_va, b, _ms, fl) in &e.loads {
        if fl & 1 != 0 { continue; }
        let mut off = 0usize;
        while off + 7 < b.len() {
            let v = u64le(b, off);
            if incode(v as i128) { disp.insert(v); funcs.insert(v); }
            off += 8;
        }
    }
    labels.extend(disp.iter().copied());
    if std::env::var("A2C_NO_PFUNCS").map(|v| v.is_empty()).unwrap_or(true) {
        for &p in &pconst { if !jtb.contains(&Some(p as i128)) { funcs.insert(p); } }
    }
    let starts: Vec<u64> = funcs.iter().copied().filter(|&f| incode(f as i128)).collect();
    let chunk_of = |t: i128| -> u64 { let k = starts.partition_point(|&s| (s as i128) <= t); starts[k.max(1) - 1] };
    let mut entries: BTreeSet<u64> = disp.clone();
    let mut rets: BTreeSet<u64> = BTreeSet::new();
    for &a in &order {
        let Some(ins) = code[&a].as_ref() else { continue };
        let m = ins.m.as_str();
        if matches!(m, "b" | "cbz" | "cbnz" | "tbz" | "tbnz") || m.starts_with("b.") {
            let t = ins.ops.last().unwrap().imm;
            if chunk_of(t as i128) != chunk_of(a as i128) { entries.insert(t as u64); }
        }
        if matches!(m, "bl" | "blr") { rets.insert(a + 4); }
    }
    // the return addresses that are entries for nothing else (a jump table's or another chunk's branch target)
    let rets: BTreeSet<u64> = rets.difference(&entries).copied().collect();
    entries.extend(rets.iter().copied());
    labels.extend(entries.iter().copied());
    let mut bounds = starts.clone(); bounds.push(hi);
    let mut chunks: Vec<(u64, usize, String)> = Vec::new();
    let mut unsup: Vec<(String, usize)> = Vec::new();
    // A chunk's function returns where the guest goes next: with bit 0 set when a ret got there (a_finish stops),
    // clear when a branch left the chunk (a_finish looks up the code there and goes on). Code is 4-aligned. A call
    // that does not come back where it was made from (a longjmp) jumps to the chunk's dispatch switch with where it came
    // back to; with LIFTER_A64_JIT=1 it returns that instead (`back` below)
    // LIFTER_A64_JIT=1: code with no translation is handed to a_jit (an emulator's, which runs it until the function
    // returns, and returns that address with bit 0 set: tools/aotjit) instead of trapping; LIFTER_A64_ONLY=<file of hex addresses>: only the functions that
    // start there are translated (the hot ones, from a profile), every other one goes to a_jit as it is
    serve();
    let jit = std::env::var("LIFTER_A64_JIT").ok().as_deref() == Some("1");
    // LIFTER_A64_NORET=1 (with LIFTER_A64_JIT=1): a chunk is not entered again after one of its calls (where a call
    // that did not come back where it was made from comes back in): the JIT runs the rest of that function instead.
    // Each such entry into a loop made the loop irreducible, and clang's WebAssembly Fix Irreducible Control Flow
    // took 88% of the compile of a frame's chunk with 512 calls in its loop
    let noret = jit && std::env::var("LIFTER_A64_NORET").ok().as_deref() == Some("1");
    let locals = std::env::var("LIFTER_A64_LOCALS").ok().as_deref() == Some("1");
    let maxt: Option<usize> = std::env::var("LIFTER_A64_MAXT").ok().and_then(|v| v.parse().ok());
    // LIFTER_A64_TARGETS=<file>: lines of hex words, a call or jump site then the targets seen there (a JIT's profile):
    // blr and br at those sites call the targets' functions directly when the register holds one of them, so that
    // the C compiler can inline them; any other target goes the usual way
    let targets: std::collections::BTreeMap<u64, Vec<u64>> = match std::env::var("LIFTER_A64_TARGETS") {
        Ok(f) if !f.is_empty() => std::fs::read_to_string(&f).map_err(|e| format!("{f}: {e}"))?.lines().filter_map(|l| {
            let w: Vec<u64> = l.split_whitespace().filter_map(|x| u64::from_str_radix(x.trim_start_matches("0x"), 16).ok()).collect();
            if w.len() >= 2 { Some((w[0], w[1..].to_vec())) } else { None } }).collect(),
        _ => Default::default(),
    };
    // LIFTER_A64_IC=<file>: lines of two hex words, a call's return address and the target that the indirect branch
    // after the call took there (a JIT's profile keyed by x30: one site of objc_msgSend, or of a stub that jumps into
    // it, sees every method, and each call site of it sees one). At a bl whose return address is in the file the
    // callee's code is copied in up to that branch (an inline cache): loads and register arithmetic on registers of
    // its own, unconditional branches followed, a br with one target in LIFTER_A64_TARGETS checked and followed, and
    // each conditional branch kept on the way that leads soonest to a br with the predicted target. Where the run
    // leaves that way, or the last br's target is another, the copy is dropped (the registers it wrote were its own,
    // the flags go back as they were, memory was only read) and the call goes the usual way; else the registers go back
    // to X and the predicted function is called directly, so that the C compiler can inline it
    let ics: std::collections::BTreeMap<u64, u64> = match std::env::var("LIFTER_A64_IC") {
        Ok(f) if !f.is_empty() => std::fs::read_to_string(&f).map_err(|e| format!("{f}: {e}"))?.lines().filter_map(|l| {
            let w: Vec<u64> = l.split_whitespace().filter_map(|x| u64::from_str_radix(x.trim_start_matches("0x"), 16).ok()).collect();
            if w.len() == 2 { Some((w[0], w[1])) } else { None } }).collect(),
        _ => Default::default(),
    };
    // LIFTER_A64_ICPROF=<hex address>: the profile for LIFTER_A64_IC, kept by the lifted code itself at that address:
    // 32,768 slots of a return address and a target, filled at each br with two or more targets outside its chunk (or
    // none known) by x30 when it is reached: the target the first time, 1 (more than one) once another comes
    let icprof: Option<u64> = std::env::var("LIFTER_A64_ICPROF").ok().and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok());
    let prof = |a: u64, st: u64, en: u64| -> String {
        match icprof {
            Some(q) if targets.get(&a).is_none_or(|v| v.iter().filter(|&&t| t < st || t >= en).count() >= 2) => format!(
                "{{u64 k_=X[30];u64 *q_=(u64 *)(__SIZE_TYPE__)(0x{q:x}ULL+(((k_*0x9E3779B97F4A7C15ULL)>>49)<<4));if(q_[0]==k_){{if(q_[1]!=t_)q_[1]=1;}}else if(!q_[0]){{q_[0]=k_;q_[1]=t_;}}}}"),
            _ => String::new(),
        }
    };
    // LIFTER_A64_ICIN=n (default 512): a chunk with up to n inline caches has them in its own code, one with more calls a
    // function of its own for each
    let icin: usize = std::env::var("LIFTER_A64_ICIN").ok().and_then(|v| v.parse().ok()).unwrap_or(512);
    // (the code from t on to a br that may go to p, as the inline cache runs it; None if there is no such way, or the
    // code on it does anything but read memory and set registers and flags)
    let ic_trace = |t: u64, p: u64| -> Option<String> {
        let ins_at = |a: u64| code.get(&a).and_then(|x| x.as_ref());
        // where control goes from a, and whether a is a br that may go to p
        let succ = |a: u64| -> (Vec<u64>, bool) {
            let Some(i) = ins_at(a) else { return (vec![], false) };
            let (m, o) = (i.m.as_str(), &i.ops);
            match m {
                "b" => (vec![o[0].imm as u64], false),
                _ if m.starts_with("b.") => (vec![a + 4, o[0].imm as u64], false),
                "cbz" | "cbnz" => (vec![a + 4, o[1].imm as u64], false),
                "tbz" | "tbnz" => (vec![a + 4, o[2].imm as u64], false),
                "br" => match targets.get(&a) { Some(v) if v.len() == 1 && v[0] != p => (vec![v[0]], false), _ => (vec![], true) },
                "bl" | "blr" | "ret" | "svc" | "brk" | "hlt" | "udf" => (vec![], false),
                _ => (vec![a + 4], false),
            }
        };
        // steps from a to such a br
        let dist = |a: u64| -> Option<usize> {
            let mut seen = HashSet::new(); let mut q = std::collections::VecDeque::from([(a, 0usize)]);
            while let Some((x, d)) = q.pop_front() {
                if d > 48 || !seen.insert(x) { continue; }
                let (n, done) = succ(x); if done { return Some(d); }
                for y in n { q.push_back((y, d + 1)); }
            }
            None
        };
        let loads = ["ldr", "ldrb", "ldrh", "ldrsb", "ldrsh", "ldrsw", "ldp", "ldpsw", "ldur", "ldurb", "ldurh", "ldursb", "ldursh", "ldursw"];
        let mut out = String::new(); let mut a = t; let mut seen = HashSet::new();
        let miss = "break;";
        loop {
            if !seen.insert(a) || seen.len() > 48 { return None; }
            let ins = ins_at(a)?; let m = ins.m.as_str();
            let (n, done) = succ(a);
            let reg = |k: usize| rr(&rname(ins.ops.get(k)?.reg)).ok();
            if done { out += &format!("if({}!=0x{p:x}ULL){miss}", reg(0)?); return Some(out); }
            if m == "br" { out += &format!("if({}!=0x{:x}ULL){miss}", reg(0)?, n[0]); a = n[0]; continue; }
            if m == "b" { a = n[0]; continue; }
            let mut cx = Cx { ins, ops: ins.ops.clone(), labels: &labels, cur: (0, 0) };
            let text = one(&mut cx, m, a, a + 4).ok()?;
            if n.len() == 2 {
                // (a conditional branch: the way on is the one nearer the br; the other is a miss)
                let (f, j) = (dist(n[0]), dist(n[1]));
                let go_j = match (f, j) { (Some(f), Some(j)) => j < f, (None, Some(_)) => true, (Some(_), None) => false, (None, None) => return None };
                let ret = cx.lab(n[1] as i64);
                if !text.ends_with(&ret) { return None; }
                let head = &text[..text.len() - ret.len()];
                if go_j { out += &format!("{head}{{}}else {miss}"); a = n[1]; } else { out += &format!("{head}{miss}"); a = n[0]; }
                continue;
            }
            if n.len() != 1 { return None; }
            let mem_ok = !text.contains("LD(") || (loads.contains(&m) && !ins.wb);
            let bad = ["ST(", "return", "goto", "a_finish", "a_chunk", "a_jit", "a_run", "trap(", "SYS(", "SVC80(", "VR[", "TPIDR", "memcpy", "dispatch"];
            // (what a miss would leave behind for the call to do again: a write to memory by an atomic, which is not ST,
            // or to a SIMD&FP register, which are not the copy's own; the copy names X alone, and the flags, by
            // A_FLAGS_ABI's macros. A SIMD&FP register as the first operand is one written, but for the compares)
            let words: Vec<&str> = text.split(|c: char| !(c.is_ascii_alphanumeric() || c == '_')).collect();
            let sp = words.contains(&"SP");
            let atomic = words.iter().any(|w| matches!(*w, "ARMW" | "ACAS") || w.starts_with("__atomic") || w.starts_with("__sync"));
            let simd_w = !matches!(m, "fcmp" | "fcmpe" | "fccmp" | "fccmpe") && ins.ops.first().is_some_and(|o| {
                rname(o.reg).is_some_and(|r| matches!(r.as_bytes(), [b'b' | b'h' | b's' | b'd' | b'q' | b'v', d, ..] if d.is_ascii_digit()))
            });
            if !mem_ok || sp || atomic || simd_w || bad.iter().any(|b| text.contains(b)) { return None; }
            out += &text; a = n[0];
        }
    };
    let only: Option<BTreeSet<u64>> = match std::env::var("LIFTER_A64_ONLY") {
        Ok(f) if !f.is_empty() => Some(std::fs::read_to_string(&f).map_err(|e| format!("{f}: {e}"))?.split_whitespace()
            .map(|w| u64::from_str_radix(w.trim_start_matches("0x"), 16).map_err(|e| format!("{f}: {w}: {e}"))).collect::<Result<_, _>>()?),
        _ => None,
    };
    if only.is_some() && !jit { return Err("LIFTER_A64_ONLY needs LIFTER_A64_JIT=1 (the functions left out run in a_jit)".into()); }
    // LIFTER_A64_HLE=<file>: lines of a hex address and a name, a guest library routine that starts there and that the
    // host does instead (rt/linux-a64/a64.h's A_HLE_<name>: memcpy, memmove, memset, bzero; on wasm, memory.copy and
    // memory.fill with -mbulk-memory). The routine's own code is not translated: its function is entered only at its
    // start, and it leaves the registers as the AAPCS64 lets a callee (x0 its result; x1 to x17 and the flags as the
    // host's routine leaves them, not as the guest's would)
    let hle: std::collections::BTreeMap<u64, String> = match std::env::var("LIFTER_A64_HLE") {
        Ok(f) if !f.is_empty() => std::fs::read_to_string(&f).map_err(|e| format!("{f}: {e}"))?.lines().filter(|l| !l.trim().is_empty()).map(|l| {
            let w: Vec<&str> = l.split_whitespace().collect();
            let a = w.first().and_then(|x| u64::from_str_radix(x.trim_start_matches("0x"), 16).ok()).ok_or_else(|| format!("{f}: {l}: not an address"))?;
            match w.get(1).copied() { Some(n @ ("memcpy" | "memmove" | "memset" | "bzero")) if w.len() == 2 => Ok((a, n.to_string())),
                _ => Err(format!("{f}: {l}: the name is one of memcpy, memmove, memset and bzero")) } }).collect::<Result<_, String>>()?,
        _ => Default::default(),
    };
    for a in hle.keys() { if !starts.contains(a) { return Err(format!("LIFTER_A64_HLE: {a:#x} is not where a function starts")); } }
    // LIFTER_A64_FLAGS=abi: each chunk keeps N, Z, C and V in locals (rt/linux-a64/a64.h's A_FLAGS_LOCAL), which the C
    // compiler can keep in registers, instead of the globals. The AAPCS64 lets it: the flags are not kept across a
    // call or a return, so code may not count on them after one. They go back to the globals (A_FLAGS_OUT) wherever a
    // branch leaves the chunk, because a guest function can span more than one chunk; a ret does not write them back
    let flags_abi = match std::env::var("LIFTER_A64_FLAGS").as_deref() {
        Ok("abi") => true,
        Ok("") | Err(_) => false,
        Ok(v) => return Err(format!("LIFTER_A64_FLAGS={v}: the one value is abi")),
    };
    // LIFTER_A64_XREGS=scalar: x0-x30 (and xzr's slot) as 32 globals, X_0 to X_31, not the array X (rt/linux-a64/a64.h's
    // A_XREGS_SCALAR). Each chunk's X[n] becomes X_n; the runtime still reads X, so a_run and the calls into a_jit and
    // SVC80 copy the 32 between the two
    let xregs = match std::env::var("LIFTER_A64_XREGS").as_deref() {
        Ok("scalar") => true,
        Ok("") | Err(_) => false,
        Ok(v) => return Err(format!("LIFTER_A64_XREGS={v}: the one value is scalar")),
    };
    // (where a call came back to when that is not the instruction after it, a longjmp's: with LIFTER_A64_JIT=1 the chunk
    // returns it, and a_finish comes into the chunk again through its dispatch switch; else it jumps to the switch. A
    // jump from each call gives a function of 2,000 calls 2,000 edges into one block, which clang took 162 s to compile
    // for wasm, 3 s with the returns: tools/aotjit/live.sh lifts such functions while the program runs)
    let back = if jit { "return r_;" } else { "{pc=r_;goto dispatch;}" };
    let to_jit = if xregs { "{a_xsave();u64 r_=a_jit(pc);a_xload();return r_;}" } else { "return a_jit(pc);" };
    // (in a chunk with the flags local, they go to the globals before a_jit, whose code may branch on into lifted code
    // with flags of its own: so `return (r_)`, which flags_out leaves be, not `return r_`, which it would write them back
    // before)
    let to_jit_in = if xregs && flags_abi { "{A_FLAGS_OUT;a_xsave();u64 r_=a_jit(pc);a_xload();return (r_);}" } else { to_jit };
    let fin = |t: String| { let t = if flags_abi { flags_out(&t) } else { t }; if xregs { xregs_out(&t) } else { t } };
    // with LIFTER_A64_ONLY, a chunk left out gets no function at all: a call into it is a_jit's, and the dispatch
    // tables hold the lifted chunks alone, so that a lift costs what its hot code costs, not what the program's does
    // (with LIFTER_A64_XREGS=scalar each still gets a function, which saves and loads the registers around a_jit)
    let prune = only.is_some() && !xregs;
    let lifted = |c: u64| !prune || only.as_ref().is_none_or(|o| o.contains(&c));
    let cn = |c: u64| if lifted(c) { format!("c_{c:x}") } else { "a_jit".to_string() };
    for (k, &st) in starts.iter().enumerate() {
        let en = bounds[k + 1];
        let mut out: Vec<String> = Vec::new();
        if let Some(n) = hle.get(&st) {
            chunks.push((st, 0, fin(format!("u64 c_{st:x}(u64 pc) {{ if(pc!=0x{st:x}ULL)trap(pc,\"into the middle of a routine the host does\"); A_HLE_{n}(); return (X[30])|1; }}"))));
            continue;
        }
        if only.as_ref().is_some_and(|o| !o.contains(&st)) {
            if !prune { chunks.push((st, 0, format!("u64 c_{st:x}(u64 pc) {{ {to_jit} }}"))); }
            continue;
        }
        out.push(format!("u64 c_{st:x}(u64 pc) {{"));
        if flags_abi { out.push("A_FLAGS_LOCAL;".into()); }
        out.push(format!("if(pc==0x{st:x}ULL)goto L{st:x};"));
        let mut sw = String::from("dispatch: switch(pc){");
        let mut ents: BTreeSet<u64> = entries.range(st..en).filter(|t| !noret || !rets.contains(t)).copied().collect(); ents.insert(st);
        for t in &ents { sw += &format!("case 0x{t:x}ULL:goto L{t:x};"); }
        out.push(sw + "}");
        // (a chunk with no calls keeps its trap: it is one whose registers can stay in locals, LIFTER_A64_LOCALS)
        if noret && rets.range(st..en).next().is_some() { out.push(format!("if(pc>=0x{st:x}ULL&&pc<0x{en:x}ULL){to_jit_in}")); }
        else { out.push(format!("if(pc>=0x{st:x}ULL&&pc<0x{en:x}ULL)trap(pc,\"no translated code at this address\");")); }
        out.push("return pc;".into());
        let mut nins = 0;
        let mut a = st;
        let helpers: std::cell::RefCell<Vec<String>> = Default::default();
        // (the chunk's call sites with an inline cache)
        let nic = if ics.is_empty() { 0 } else { (st..en).step_by(4).filter(|&a| ics.contains_key(&(a + 4)) && code.get(&a).and_then(|x| x.as_ref()).is_some_and(|i| i.m == "bl")).count() };
        while a < en {
            let ins = code.get(&a).and_then(|x| x.as_ref());
            if labels.contains(&a) || a == st { out.push(format!("L{a:x}:")); }
            let Some(ins) = ins else {
                let r = rdn(a as i128, 4, false).and_then(|w| raw(w as u32, a));
                out.push(r.unwrap_or_else(|| format!("trap(0x{a:x}ULL,\"undecoded\");"))); a += 4; continue
            };
            let m = ins.m.as_str(); let ops = &ins.ops; let nx = a + 4; nins += 1;
            let mut cx = Cx { ins, ops: ops.clone(), labels: &labels, cur: (st, en) };
            let body: R<String> = (|| {
                if m == "bl" && !xregs && ics.get(&nx).is_some_and(|&p| (starts.binary_search(&p).is_ok() || entries.contains(&p)) && lifted(chunk_of(p as i128))) {
                    let t = ops.first().ok_or(())?.imm as u64; let p = ics[&nx];
                    let generic = format!("{}(0x{t:x}ULL)", cn(chunk_of(t as i128)));
                    match ic_trace(t, p) {
                        Some(tr) => {
                            // (the copy's registers, as scalars of its own (an array of them a site took the C
                            // compiler's SROA 8 of 12 s for a frame of 1,024 sites): every one it names, in and, if it
                            // reaches the call, out)
                            let mut regs = BTreeSet::new(); let mut t2 = String::new(); let mut i = 0;
                            while let Some(k) = tr[i..].find("X[") {
                                let j = i + k + 2; let e = j + tr[j..].find(']').ok_or(())?; let r = tr[j..e].parse::<usize>().map_err(|_| ())?;
                                regs.insert(r); t2 += &tr[i..i + k]; t2 += &format!("x{r}_"); i = e + 1;
                            }
                            t2 += &tr[i..]; let tr = t2;
                            let cin: String = regs.iter().map(|r| format!("u64 x{r}_=X[{r}];")).collect();
                            let cout: String = regs.iter().map(|r| format!("X[{r}]=x{r}_;")).collect();
                            // (its flags its own as well, by A_FLAGS_ABI's macros, which write the N, Z, C and V in scope: as the
                            // functions of rt/linux-a64/a64.h, which write the globals, each site's compare was a call; they go
                            // to the globals only when the copy reaches the call)
                            let core = format!("u32 fN_=N,fZ_=Z,fC_=C,fV_=V;int h_=0;\n{IC_FLAGS_IN}\n{{u32 N=fN_,Z=fZ_,C=fC_,V=fV_;{cin}do{{{tr}{cout}fN_=N;fZ_=Z;fC_=C;fV_=V;h_=1;}}while(0);}}\n{IC_FLAGS_OUT}\n");
                            let p_ = format!("c_{:x}(0x{p:x}ULL)", chunk_of(p as i128));
                            if nic <= icin {
                                Ok(format!("X[30]=0x{nx:x}ULL;{{u64 r_;{core}if(__builtin_expect(h_,1)){{N=fN_;Z=fZ_;C=fC_;V=fV_;r_={p_};}}else r_={generic};r_=a_finish(r_);if(UNLIKELY(r_!=0x{nx:x}ULL)){back}}}"))
                            } else {
                                // (past LIFTER_A64_ICIN sites a chunk, each in a function of its own, which the site calls as it
                                // would the callee: in the caller, a frame of 1,024 took the C compiler 30 s, not 6, most of it in
                                // SROA and WebAssembly's FixIrreducibleControlFlow, which grow with the blocks of the frame's
                                // loop; and it ran in 2.9 ms, not 5.2. A frame of 512, inline: 1.2 ms, not 1.8 to 2.1)
                                helpers.borrow_mut().push(format!("__attribute__((noinline)) static u64 ic_{nx:x}(void) {{{core}if(__builtin_expect(h_,1)){{N=fN_;Z=fZ_;C=fC_;V=fV_;u64 r_;[[clang::always_inline]] r_={p_};return r_;}}return {generic};}}"));
                                Ok(format!("X[30]=0x{nx:x}ULL;{{u64 r_=a_finish(ic_{nx:x}());if(UNLIKELY(r_!=0x{nx:x}ULL)){back}}}"))
                            }
                        }
                        None => Ok(format!("X[30]=0x{nx:x}ULL;{{u64 r_=a_finish({generic});if(UNLIKELY(r_!=0x{nx:x}ULL)){back}}}")),
                    }
                } else if m == "bl" {
                    let t = ops.first().ok_or(())?.imm as i128;
                    Ok(format!("X[30]=0x{nx:x}ULL;{{u64 r_=a_finish({}(0x{}ULL));if(UNLIKELY(r_!=0x{nx:x}ULL)){back}}}", cn(chunk_of(t)), hx(t)))
                } else if m == "blr" && targets.get(&a).is_some_and(|t| maxt.is_none_or(|x| t.len() <= x)) {
                    let mut e = String::from("a_finish(a_chunk(t_)(t_))");
                    for &t in targets[&a].iter().rev() { if (starts.binary_search(&t).is_ok() || entries.contains(&t)) && lifted(chunk_of(t as i128)) { e = format!("(t_==0x{t:x}ULL?a_finish(c_{:x}(0x{t:x}ULL)):{e})", chunk_of(t as i128)); } }
                    Ok(format!("{{u64 t_={};X[30]=0x{nx:x}ULL;u64 r_={e};if(UNLIKELY(r_!=0x{nx:x}ULL)){back}}}", rr(&rname(ops.first().ok_or(())?.reg))?))
                } else if m == "br" && targets.get(&a).is_some_and(|t| maxt.is_none_or(|x| t.len() <= x)) {
                    let mut e = String::new();
                    for &t in &targets[&a] { if (t < st || t >= en) && (starts.binary_search(&t).is_ok() || entries.contains(&t)) && lifted(chunk_of(t as i128)) { e += &format!("if(t_==0x{t:x}ULL)return c_{:x}(0x{t:x}ULL);", chunk_of(t as i128)); } }
                    Ok(format!("{{u64 t_={};{}{e}pc=t_;goto dispatch;}}", rr(&rname(ops.first().ok_or(())?.reg))?, prof(a, st, en)))
                } else if m == "br" && icprof.is_some() {
                    Ok(format!("{{u64 t_={};{}pc=t_;goto dispatch;}}", rr(&rname(ops.first().ok_or(())?.reg))?, prof(a, st, en)))
                } else if m == "blr" {
                    Ok(format!("{{u64 t_={};X[30]=0x{nx:x}ULL;u64 r_=a_finish(a_chunk(t_)(t_));if(UNLIKELY(r_!=0x{nx:x}ULL)){back}}}", rr(&rname(ops.first().ok_or(())?.reg))?))
                } else if m == "ret" {
                    Ok(format!("return ({})|1;", if !ops.is_empty() { rr(&rname(ops[0].reg))? } else { "X[30]".into() }))
                } else { one(&mut cx, m, a, nx) }
            })();
            let body = match body {
                Ok(b) => b,
                Err(()) => {
                    let om = ins.om.as_str();
                    if let Some(u) = unsup.iter_mut().find(|u| u.0 == om) { u.1 += 1 } else { unsup.push((om.to_string(), 1)); }
                    format!("trap(0x{a:x}ULL,\"not translated: {om} {}\");", ins.op_str)
                }
            };
            out.push(format!("/*{a:x} {} {}*/ {body}", ins.om, ins.op_str));
            a += 4;
        }
        out.push(format!("return 0x{en:x}ULL;"));
        out.push("}".into());
        // (LIFTER_A64_XREGS keeps the registers as scalars of their own already: the locals are for the array)
        if locals && !xregs { localize(&mut out); }
        let text = out.join("\n");
        // (LIFTER_A64_IC's functions, ahead of the chunk that calls them)
        let mut h = helpers.into_inner().join("\n"); if !h.is_empty() { h.push('\n'); }
        chunks.push((st, nins, h + &fin(text)));
    }
    // the program's segments and the dispatch tables
    let mut hdr: Vec<String> = Vec::new();
    // LIFTER_A64_NOSEGS=1: no copy of the program's bytes, for code that runs on memory the program is already in
    // (tools/aotjit/live-lift.sh: the JIT's)
    let nosegs = std::env::var("LIFTER_A64_NOSEGS").ok().as_deref() == Some("1");
    for (i, (_va, b, _ms, _fl)) in e.loads.iter().enumerate() {
        if nosegs { break; }
        let mut s = format!("static const unsigned char seg{i}[] = {{");
        let mut first = true;
        for x in b { if !first { s.push(','); } first = false; s += &x.to_string(); }
        hdr.push(s + "};");
    }
    if nosegs { hdr.push("const struct a_seg a_segs[1]; const int a_nsegs = 0;".into()); } else {
    hdr.push(format!("const struct a_seg a_segs[] = {{{}}};", e.loads.iter().enumerate().map(|(i, (va, b, ms, _))| format!("{{0x{va:x}ULL,seg{i},{},{ms}}}", b.len())).collect::<Vec<_>>().join(",")));
    hdr.push(format!("const int a_nsegs = {};", e.loads.len())); }
    let first = e.loads.iter().min_by_key(|s| s.0).ok_or("no PT_LOAD")?;
    hdr.push(format!("const u64 a_entry = 0x{:x}ULL, a_phdr = 0x{:x}ULL; const int a_phnum = {}, a_phent = {};", e.entry, first.0 + e.phoff, e.phnum, e.phentsize));
    let decl: String = starts.iter().filter(|&&st| lifted(st)).map(|st| format!("u64 c_{st:x}(u64);\n")).collect();
    // LIFTER_A64_MAXT=n: an indirect branch with more than n targets in LIFTER_A64_TARGETS gets none of them as compares
    // (objc_msgSend's one br sees every method), only the cache of chunks by address. With a JIT (LIFTER_A64_JIT) that
    // cache is 16,384 entries with a multiplicative hash instead of 1,024 by the address's low bits
    let (nck, ckh) = if jit { (16384, "(unsigned)((pc * 0x9E3779B97F4A7C15ULL) >> 50)") } else { (1024, "(unsigned)(pc >> 2) & 1023") };
    let header = format!("{}#include \"{rt_header}\"\n{decl}{}typedef u64 (*a_fn)(u64);\nextern u64 a_ck[{nck}]; extern a_fn a_cf[{nck}];\na_fn a_chunk_slow(u64 pc);\nstatic inline a_fn a_chunk(u64 pc) {{ unsigned h = {ckh}; return UNLIKELY(a_ck[h] != pc) ? a_chunk_slow(pc) : a_cf[h]; }}\nstatic inline u64 a_finish(u64 r) {{ while (!(r & 1)) r = a_chunk(r)(r); return r & ~1ULL; }}\n", format!("{}{}", if flags_abi { "#define A_FLAGS_ABI 1\n" } else { "" }, if xregs { "#define A_XREGS_SCALAR 1\n" } else { "" }), if jit { "u64 a_jit(u64 pc);\n" } else { "" });
    let mut main_c = vec![format!("#include \"{prog_header}\"")];
    main_c.extend(hdr);
    // the dispatch table: where each chunk starts, and its function; with LIFTER_A64_ONLY, the lifted chunks' and,
    // where code that is not lifted follows one, c_none from there on
    let mut tbl: Vec<(u64, String)> = Vec::new();
    for &st in &starts {
        if lifted(st) { tbl.push((st, format!("c_{st:x}"))); } else if tbl.last().is_none_or(|l| l.1 != "c_none") { tbl.push((st, "c_none".into())); }
    }
    if prune { main_c.push(format!("static u64 c_none(u64 pc) {{ {to_jit} }}")); }
    main_c.push(format!("static const u64 a_starts[] = {{{}}};", tbl.iter().map(|s| format!("0x{:x}ULL", s.0)).collect::<Vec<_>>().join(",")));
    main_c.push(format!("static const a_fn a_fns[] = {{{}}};", tbl.iter().map(|s| s.1.clone()).collect::<Vec<_>>().join(",")));
    if !prune { main_c.push(if jit { format!("static u64 c_none(u64 pc) {{ {to_jit} }}") } else { "static u64 c_none(u64 pc) { trap(pc, \"no translated code at this address\"); }".to_string() }); }
    main_c.push(format!("u64 a_ck[{nck}] = {{[0 ... {}] = 1}}; a_fn a_cf[{nck}];", nck - 1));
    main_c.push(format!("a_fn a_chunk_slow(u64 pc) {{ unsigned h = {ckh}; int lo = 0; if (pc < 0x{:x}ULL || pc >= 0x{hi:x}ULL) return c_none; int n = {}; while (n - lo > 1) {{ int m = (lo + n) / 2; if (a_starts[m] <= pc) lo = m; else n = m; }} a_ck[h] = pc; a_cf[h] = a_fns[lo]; return a_fns[lo]; }}", starts[0], tbl.len()));
    main_c.push(if xregs { "A_X32(A_XDEF)\nu64 a_run(u64 pc) { a_xload(); u64 r = a_finish(a_chunk(pc)(pc)); a_xsave(); return r; }".into() } else { "u64 a_run(u64 pc) { u64 r = a_finish(a_chunk(pc)(pc)); return r; }".into() });
    let main = main_c.join("\n") + "\n";
    let total: usize = chunks.iter().map(|c| c.1).sum();
    let nfiles = (total / 2500).clamp(1, 32);
    let per = total as f64 / nfiles as f64 + 1.0;
    let mut files: Vec<Vec<String>> = Vec::new(); let mut acc = 0usize; let mut part: Vec<String> = Vec::new();
    for c in chunks { part.push(c.2); acc += c.1; if acc as f64 >= per { files.push(std::mem::take(&mut part)); acc = 0; } }
    if !part.is_empty() { files.push(part); }
    let chunks_c: Vec<String> = files.iter().map(|f| format!("#include \"{prog_header}\"\n{}\n", f.join("\n"))).collect();
    let ndec = code.values().filter(|x| x.is_some()).count();
    eprintln!("lifter (a64): {} words ({ndec} decoded), {} functions in {} files, {jt_ok}/{jt_tables} jump tables (unresolved: {}), {} labels, {} dispatch targets, not translated: {}",
        code.len(), starts.len(), chunks_c.len(), if jt_fail.is_empty() { "none".into() } else { jt_fail.iter().map(|x| format!("{x:#x}")).collect::<Vec<_>>().join(" ") },
        labels.len(), disp.len(), if unsup.is_empty() { "none".into() } else { unsup.iter().map(|(m, n)| format!("{m}:{n}")).collect::<Vec<_>>().join(" ") });
    Ok(Output { header, main, chunks: chunks_c })
}

// LIFTER_A64_LOCALS=1: a chunk that calls no other code keeps the guest's general registers it names in a local
// array (X shadowed inside the function), loaded from the global X at its entry, stored back before every return
// (and trap). clang can then keep
// them in machine registers (wasm locals) across the chunk's blocks and its dispatch, where a global X costs a load
// and a store at every use that crosses a block. A chunk that indexes X with anything but a constant is left alone
// LIFTER_A64_IC's functions keep the flags in locals of their own: A_FLAGS_ABI's macros, which write whichever N, Z, C
// and V are in scope, in place of the runtime's own for the function (whichever they are), and its own back after it
const IC_FLAGS_IN: &str = "#pragma push_macro(\"ADDC64\")\n#pragma push_macro(\"ADDC32\")\n#pragma push_macro(\"LOG64\")\n#pragma push_macro(\"LOG32\")\n#pragma push_macro(\"NZCVI\")\n#pragma push_macro(\"FCMP\")\n#undef ADDC64\n#undef ADDC32\n#undef LOG64\n#undef LOG32\n#undef NZCVI\n#undef FCMP\n\
#define ADDC64(x_, y_, c_) ({ u64 F_a = (x_), F_b = (y_); u32 F_c = (c_); u64 F_r = F_a + F_b + F_c; u128 F_w = (u128)F_a + F_b + F_c; N = F_r >> 63; Z = F_r == 0; C = (u32)(F_w >> 64); V = (((F_a ^ F_r) & (F_b ^ F_r)) >> 63) & 1; F_r; })\n\
#define ADDC32(x_, y_, c_) ({ u32 F_a = (x_), F_b = (y_); u32 F_c = (c_); u32 F_r = F_a + F_b + F_c; u64 F_w = (u64)F_a + F_b + F_c; N = F_r >> 31; Z = F_r == 0; C = (u32)(F_w >> 32); V = (((F_a ^ F_r) & (F_b ^ F_r)) >> 31) & 1; F_r; })\n\
#define LOG64(x_) ({ u64 F_r = (x_); N = F_r >> 63; Z = F_r == 0; C = 0; V = 0; F_r; })\n\
#define LOG32(x_) ({ u32 F_r = (x_); N = F_r >> 31; Z = F_r == 0; C = 0; V = 0; F_r; })\n\
#define NZCVI(x_) do { u32 F_f = (x_); N = (F_f >> 3) & 1; Z = (F_f >> 2) & 1; C = (F_f >> 1) & 1; V = F_f & 1; } while (0)\n\
#define FCMP(x_, y_) do { double F_x = (x_), F_y = (y_); if (F_x != F_x || F_y != F_y) NZCVI(3); else if (F_x == F_y) NZCVI(6); else if (F_x < F_y) NZCVI(8); else NZCVI(2); } while (0)";
const IC_FLAGS_OUT: &str = "#undef ADDC64\n#undef ADDC32\n#undef LOG64\n#undef LOG32\n#undef NZCVI\n#undef FCMP\n#pragma pop_macro(\"ADDC64\")\n#pragma pop_macro(\"ADDC32\")\n#pragma pop_macro(\"LOG64\")\n#pragma pop_macro(\"LOG32\")\n#pragma pop_macro(\"NZCVI\")\n#pragma pop_macro(\"FCMP\")";

fn localize(out: &mut Vec<String>) {
    let mut regs: BTreeSet<usize> = BTreeSet::new();
    for l in out.iter() {
        let b = l.as_bytes(); let mut i = 0;
        while let Some(k) = l[i..].find("X[") {
            let j = i + k;
            if j > 0 && (b[j - 1].is_ascii_alphanumeric() || b[j - 1] == b'_') { i = j + 2; continue; }
            let e = match l[j + 2..].find(']') { Some(e) => j + 2 + e, None => return };
            match l[j + 2..e].parse::<usize>() { Ok(n) if n < 32 => { regs.insert(n); } _ => return }
            i = e;
        }
    }
    if regs.is_empty() { return; }
    // only a chunk that calls nothing (but trap, which ends the run): at a call every register the chunk names would
    // go back to X and come back after it, and the copies cost calls more than the locals save (objc and virt in
    // fixtures/a64bench ran half as fast)
    if out.iter().any(|l| ["a_finish(", "a_jit(", "SYS(", "SVC80("].iter().any(|c| l.contains(c))) { return; }
    let sync_out: String = regs.iter().map(|k| format!("Xg_[{k}]=X[{k}];")).collect();
    let sync_in: String = regs.iter().map(|k| format!("X[{k}]=Xg_[{k}];")).collect();
    let calls: [(&str, bool); 5] = [("a_finish(", true), ("a_jit(", true), ("SYS(", true), ("trap(", false), ("SVC80(", false)];
    let wrap = |l: &str| -> String {
        let mut r = String::new(); let mut i = 0; let b = l.as_bytes();
        'outer: while i < l.len() {
            if l[i..].starts_with("/*") { if let Some(e) = l[i..].find("*/") { r += &l[i..i + e + 2]; i += e + 2; continue; } }
            if l[i..].starts_with('"') { let e = l[i + 1..].find('"').map(|e| i + e + 2).unwrap_or(l.len()); r += &l[i..e]; i = e; continue; }
            let word = i == 0 || !(b[i - 1].is_ascii_alphanumeric() || b[i - 1] == b'_');
            if word {
                for (c, val) in calls {
                    if l[i..].starts_with(c) {
                        let mut d = 0; let mut e = i + c.len() - 1;
                        while e < l.len() { match b[e] { b'(' => d += 1, b')' => { d -= 1; if d == 0 { break; } } _ => {} } e += 1; }
                        let call = &l[i..=e.min(l.len() - 1)];
                        r += &if val { format!("({{{sync_out}u64 r__={call};{sync_in}r__;}})") } else { format!("({{{sync_out}{call};{sync_in}}})") };
                        i = e + 1; continue 'outer;
                    }
                }
                if l[i..].starts_with("return ") || l[i..].starts_with("return(") {
                    let e = l[i..].find(';').map(|e| i + e).unwrap_or(l.len() - 1);
                    r += &format!("{{{sync_out}{}}}", &l[i..=e]); i = e + 1; continue;
                }
            }
            let ch = l[i..].chars().next().unwrap(); r.push(ch); i += ch.len_utf8();
        }
        r
    };
    for k in 1..out.len() { out[k] = wrap(&out[k]); }
    out[0] = format!("{}u64 *const Xg_=X;u64 X[32];{sync_in}", out[0]);
}
// LIFTER_A64_SERVE=1: the program is decoded and its functions found once, and then lifted as many times as asked,
// from what comes after that: a line on stdin, `<only> <targets> <dir>` (LIFTER_A64_ONLY's and LIFTER_A64_TARGETS's
// files; - for none; and after them, optionally, LIFTER_A64_IC's file and LIFTER_A64_ICPROF's address, - for none), lifts into <dir> (named as the output given) in a child that starts where the analysis ended,
// and `lifted <status>` on stdout says it is done (`ready <ms>` first, once the analysis is). For a JIT that lifts what turns hot while the program runs
// (tools/aotjit/live.mjs): the analysis, which costs what the whole program does (most of a lift of a few chunks of a
// framework-sized one), runs once, before anything is hot
static START: std::sync::OnceLock<std::time::Instant> = std::sync::OnceLock::new();
fn serve() {
    if std::env::var("LIFTER_A64_SERVE").ok().as_deref() != Some("1") { return; }
    extern "C" { fn fork() -> i32; fn waitpid(pid: i32, status: *mut i32, options: i32) -> i32; fn dup2(a: i32, b: i32) -> i32; }
    use std::io::{BufRead, Write};
    std::env::remove_var("LIFTER_A64_SERVE");
    let _ = writeln!(std::io::stdout(), "ready {}", START.get().map_or(0, |t| t.elapsed().as_millis())); let _ = std::io::stdout().flush();
    for l in std::io::stdin().lock().lines() {
        let Ok(l) = l else { break };
        let w: Vec<&str> = l.split_whitespace().collect();
        if w.len() != 3 && w.len() != 5 { let _ = writeln!(std::io::stdout(), "lifted 2"); let _ = std::io::stdout().flush(); continue; }
        let pid = unsafe { fork() };
        if pid == 0 {
            // the child: the lift's own output goes to stderr, stdout is the requests' answers
            unsafe { dup2(2, 1); }
            for (k, v) in [("LIFTER_A64_ONLY", w[0]), ("LIFTER_A64_TARGETS", w[1]), ("LIFTER_A64_IC", w.get(3).copied().unwrap_or("-")),
                           ("LIFTER_A64_ICPROF", w.get(4).copied().unwrap_or("-"))] { if v == "-" { std::env::remove_var(k) } else { std::env::set_var(k, v) } }
            std::env::set_var("LIFTER_A64_OUT", w[2]);
            return;
        }
        let mut st = 0; if pid > 0 { unsafe { waitpid(pid, &mut st, 0); } }
        let _ = writeln!(std::io::stdout(), "lifted {}", if pid > 0 { st } else { -1 }); let _ = std::io::stdout().flush();
    }
    std::process::exit(0);
}

pub fn lift(exe: &std::path::Path, out: &std::path::Path) -> Result<(), String> {
    let data = std::fs::read(exe).map_err(|e| format!("{}: {e}", exe.display()))?;
    let dir = out.parent().filter(|p| !p.as_os_str().is_empty()).unwrap_or(std::path::Path::new("."));
    let stem = out.file_stem().and_then(|s| s.to_str()).unwrap_or("app");
    let w = |p: std::path::PathBuf, s: &str| std::fs::write(&p, s).map_err(|e| format!("{}: {e}", p.display()));
    if std::env::var("LIFTER_A2C_NAMES").ok().as_deref() == Some("1") {
        let o = translate(&data, "a2c-rt.h", "prog.h")?;
        std::fs::create_dir_all(out).map_err(|e| e.to_string())?;
        w(out.join("prog.h"), &o.header)?; w(out.join("prog.c"), &o.main)?;
        for (i, c) in o.chunks.iter().enumerate() { w(out.join(format!("chunk{i}.c")), c)?; }
        return Ok(());
    }
    let h = format!("{stem}_a64.h");
    let o = translate(&data, "linux-a64/a64.h", &h)?;
    // a lift that LIFTER_A64_SERVE asked for: into the directory the request named
    let served = std::env::var("LIFTER_A64_OUT").ok().map(std::path::PathBuf::from);
    let dir = served.as_deref().unwrap_or(dir); let o_main = served.as_ref().map(|d| d.join(format!("{stem}.c")));
    let out = o_main.as_deref().unwrap_or(out);
    w(dir.join(&h), &o.header)?;
    w(out.to_path_buf(), &o.main)?;
    if let Ok(rd) = std::fs::read_dir(dir) {
        for f in rd.flatten() {
            let n = f.file_name().to_string_lossy().into_owned();
            if n.starts_with(&format!("{stem}_")) && (n.ends_with(".c") || n.ends_with(".c.o")) { let _ = std::fs::remove_file(f.path()); }
        }
    }
    for (i, c) in o.chunks.iter().enumerate() { w(dir.join(format!("{stem}_{i}.c")), c)?; }
    w(dir.join("app.env"), "GUEST_BITS=64\nOS=linuxa64\n")?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn py_like() {
        assert_eq!(pyrepr(1.0), "1.0"); assert_eq!(pyrepr(18446744073709551616.0), "1.8446744073709552e+19"); assert_eq!(pyrepr(1e-5), "1e-05");
        assert_eq!(hx(-31), "-1f"); assert_eq!(find_lane("w0, v1.s[2]"), Some('s'));
        assert_eq!(rr(&Some("w3".into())), Ok("((u32)X[3])".into())); assert!(rr(&None).is_err()); assert!(vreg(&Some("xzr".into())).is_err());
    }
    #[test]
    fn arm64e() {
        assert_eq!(half_bits(1.0), Ok(0x3c00)); assert_eq!(half_bits(-0.125), Ok(0xb000)); assert_eq!(half_bits(31.0), Ok(0x4fc0));
        assert!(half_bits(0.1).is_err()); assert!(half_bits(65536.0).is_err());
    }
}

// LIFTER_A64_FLAGS=abi: every return in a chunk but a ret's (`return (x)|1;`) and the bodies' comments writes the flags
// back first: `return e;` becomes `{A_FLAGS_OUT;return e;}`, which is still one statement after an if
// LIFTER_A64_XREGS=scalar: X[n] (n a number) as X_n, outside each line's leading /*...*/ (the instruction's text)
fn xregs_out(c: &str) -> String {
    let mut o = String::with_capacity(c.len());
    for line in c.split_inclusive('\n') {
        let (cmt, code) = match line.strip_prefix("/*").and_then(|r| r.find("*/").map(|k| k + 4)) { Some(k) => line.split_at(k), None => ("", line) };
        o.push_str(cmt);
        let b = code.as_bytes();
        let mut i = 0;
        while i < b.len() {
            if b[i] == b'X' && b.get(i + 1) == Some(&b'[') && (i == 0 || !(b[i - 1].is_ascii_alphanumeric() || b[i - 1] == b'_')) {
                let d = b[i + 2..].iter().take_while(|c| c.is_ascii_digit()).count();
                if d > 0 && b.get(i + 2 + d) == Some(&b']') { o.push_str("X_"); o.push_str(&code[i + 2..i + 2 + d]); i += 3 + d; continue; }
            }
            let ch = code[i..].chars().next().unwrap(); o.push(ch); i += ch.len_utf8();
        }
    }
    o
}

fn flags_out(c: &str) -> String {
    let mut o = String::with_capacity(c.len() + c.len() / 8);
    for line in c.split_inclusive('\n') {
        let (code, cmt) = match line.strip_prefix("/*").and_then(|r| r.find("*/").map(|k| k + 4)) { Some(k) => line.split_at(k), None => ("", line) };
        o.push_str(code);
        let mut rest = cmt;
        while let Some(k) = rest.find("return ") {
            let after = &rest[k + 7..];
            if after.starts_with('(') { o.push_str(&rest[..k + 7]); rest = after; continue; }
            let e = after.find(';').map(|e| e + 1).unwrap_or(after.len());
            o.push_str(&rest[..k]); o.push_str("{A_FLAGS_OUT;return "); o.push_str(&after[..e]); o.push('}');
            rest = &after[e..];
        }
        o.push_str(rest);
    }
    o
}
