// SPDX-License-Identifier: GPL-2.0-or-later
//! The RV64GC front end: a static riscv64 Linux ELF to C (ported from tools/multiisa/rv2c/rv2c.py, whose
//! output it reproduces byte for byte).
//!
//! Registers are C locals, direct branches are gotos, indirect jumps go through a dense pc table. The code is
//! cut into chunks (runs of whole functions of up to 600 instructions), each one C function that keeps the
//! registers it uses as locals; leaving a chunk stores them back to `R` and returns the next pc. A call is a
//! nested run (`rv_call`) until it returns, so a return address is no entry of a chunk; small leaf functions
//! are inlined or copied into the chunks that call them. The runtime (memory, the Linux syscalls on top of
//! WASI, float helpers) is rt/linux-rv64.
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::fmt::Write as _;

const BRANCHES: [&str; 6] = ["beq", "bne", "blt", "bge", "bltu", "bgeu"];

#[derive(Clone, Debug)]
struct Ins { n: String, rd: u32, rs1: u32, rs2: u32, rs3: u32, imm: i64, rm: u32 }

fn sx(v: u64, bits: u32) -> i64 {
    let v = v & ((1u64 << bits) - 1);
    if v >> (bits - 1) != 0 { v as i64 - (1i64 << bits) } else { v as i64 }
}
fn bits(v: u32, hi: u32, lo: u32) -> u32 { (v >> lo) & ((1u32 << (hi - lo + 1)) - 1) }

fn dec32(w: u32) -> Option<Ins> {
    let op = w & 0x7f; let rd = bits(w, 11, 7); let f3 = bits(w, 14, 12); let rs1 = bits(w, 19, 15); let rs2 = bits(w, 24, 20);
    let f7 = w >> 25;
    let imm_i = sx((w >> 20) as u64, 12);
    let imm_s = sx(((bits(w, 31, 25) << 5) | rd) as u64, 12);
    let imm_b = sx(((bits(w, 31, 31) << 12) | (bits(w, 7, 7) << 11) | (bits(w, 30, 25) << 5) | (bits(w, 11, 8) << 1)) as u64, 13);
    let imm_u = sx((w & 0xfffff000) as u64, 32);
    let imm_j = sx(((bits(w, 31, 31) << 20) | (bits(w, 19, 12) << 12) | (bits(w, 20, 20) << 11) | (bits(w, 30, 21) << 1)) as u64, 21);
    let d = |n: &str, imm: i64| Some(Ins { n: n.to_string(), rd, rs1, rs2, rs3: 0, imm, rm: f3 });
    match op {
        0x37 => d("lui", imm_u),
        0x17 => d("auipc", imm_u),
        0x6f => d("jal", imm_j),
        0x67 if f3 == 0 => d("jalr", imm_i),
        0x63 => match f3 { 0 => d("beq", imm_b), 1 => d("bne", imm_b), 4 => d("blt", imm_b), 5 => d("bge", imm_b), 6 => d("bltu", imm_b), 7 => d("bgeu", imm_b), _ => None },
        0x03 => ["lb", "lh", "lw", "ld", "lbu", "lhu", "lwu"].get(f3 as usize).and_then(|n| d(n, imm_i)),
        0x23 => ["sb", "sh", "sw", "sd"].get(f3 as usize).and_then(|n| d(n, imm_s)),
        0x13 => match f3 {
            1 => if bits(w, 31, 26) == 0 { d("slli", bits(w, 25, 20) as i64) } else { None },
            5 => { let t = bits(w, 31, 26); if t == 0 { d("srli", bits(w, 25, 20) as i64) } else if t == 0x10 { d("srai", bits(w, 25, 20) as i64) } else { None } }
            _ => d(["addi", "", "slti", "sltiu", "xori", "", "ori", "andi"][f3 as usize], imm_i),
        },
        0x1b => {
            if f3 == 0 { d("addiw", imm_i) } else if f3 == 1 && f7 == 0 { d("slliw", rs2 as i64) } else if f3 == 5 && f7 == 0 { d("srliw", rs2 as i64) } else if f3 == 5 && f7 == 0x20 { d("sraiw", rs2 as i64) } else { None }
        }
        0x33 => match f7 {
            0 => d(["add", "sll", "slt", "sltu", "xor", "srl", "or", "and"][f3 as usize], 0),
            0x20 => match f3 { 0 => d("sub", 0), 5 => d("sra", 0), _ => None },
            1 => d(["mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu"][f3 as usize], 0),
            _ => None,
        },
        0x3b => match (f7, f3) {
            (0, 0) => d("addw", 0), (0, 1) => d("sllw", 0), (0, 5) => d("srlw", 0),
            (0x20, 0) => d("subw", 0), (0x20, 5) => d("sraw", 0),
            (1, 0) => d("mulw", 0), (1, 4) => d("divw", 0), (1, 5) => d("divuw", 0), (1, 6) => d("remw", 0), (1, 7) => d("remuw", 0),
            _ => None,
        },
        0x0f => d("fence", 0),
        0x73 => {
            if w == 0x73 { d("ecall", 0) } else if w == 0x100073 { d("ebreak", 0) } else if [1, 2, 3, 5, 6, 7].contains(&f3) { d("csr", (w >> 20) as i64) } else { None }
        }
        0x2f if f3 == 2 || f3 == 3 => {
            let sz = if f3 == 2 { "w" } else { "d" };
            let n = match w >> 27 { 2 => "lr", 3 => "sc", 1 => "amoswap", 0 => "amoadd", 4 => "amoxor", 12 => "amoand", 8 => "amoor", 16 => "amomin", 20 => "amomax", 24 => "amominu", 28 => "amomaxu", _ => return None };
            d(&format!("{n}.{sz}"), 0)
        }
        0x07 => match f3 { 2 => d("flw", imm_i), 3 => d("fld", imm_i), _ => None },
        0x27 => match f3 { 2 => d("fsw", imm_s), 3 => d("fsd", imm_s), _ => None },
        0x43 | 0x47 | 0x4b | 0x4f => {
            let fmt = bits(w, 26, 25);
            if fmt > 1 { return None; }
            let n = match op { 0x43 => "fmadd", 0x47 => "fmsub", 0x4b => "fnmsub", _ => "fnmadd" };
            Some(Ins { n: format!("{n}{}", if fmt == 0 { ".s" } else { ".d" }), rd, rs1, rs2, rs3: w >> 27, imm: 0, rm: f3 })
        }
        0x53 => {
            let fmt = f7 & 3;
            let s = match fmt { 0 => ".s", 1 => ".d", _ => return None };
            let f5 = f7 >> 2;
            let ws = ["w", "wu", "l", "lu"];
            match f5 {
                0 => d(&format!("fadd{s}"), 0),
                1 => d(&format!("fsub{s}"), 0),
                2 => d(&format!("fmul{s}"), 0),
                3 => d(&format!("fdiv{s}"), 0),
                11 if rs2 == 0 => d(&format!("fsqrt{s}"), 0),
                4 => if f3 < 3 { d(&format!("{}{s}", ["fsgnj", "fsgnjn", "fsgnjx"][f3 as usize]), 0) } else { None },
                5 => if f3 < 2 { d(&format!("{}{s}", ["fmin", "fmax"][f3 as usize]), 0) } else { None },
                8 => if fmt == 0 && rs2 == 1 { d("fcvt.s.d", 0) } else if fmt == 1 && rs2 == 0 { d("fcvt.d.s", 0) } else { None },
                20 => if f3 < 3 { d(&format!("{}{s}", ["fle", "flt", "feq"][f3 as usize]), 0) } else { None },
                24 => if rs2 < 4 { d(&format!("fcvt.{}{s}", ws[rs2 as usize]), 0) } else { None },
                26 => if rs2 < 4 { d(&format!("fcvt{s}.{}", ws[rs2 as usize]), 0) } else { None },
                28 if rs2 == 0 => if f3 == 0 { d(if fmt == 0 { "fmv.x.w" } else { "fmv.x.d" }, 0) } else if f3 == 1 { d(&format!("fclass{s}"), 0) } else { None },
                30 if rs2 == 0 && f3 == 0 => d(if fmt == 0 { "fmv.w.x" } else { "fmv.d.x" }, 0),
                _ => None,
            }
        }
        _ => None,
    }
}

fn dec16(h: u32) -> Option<Ins> {
    let op = h & 3; let f3 = h >> 13;
    let d = |n: &str, rd: u32, rs1: u32, rs2: u32, imm: i64| Some(Ins { n: n.to_string(), rd, rs1, rs2, rs3: 0, imm, rm: 7 });
    let r3 = |hi: u32| 8 + bits(h, hi, hi - 2);
    if h == 0 { return None; }
    if op == 0 {
        let (rd_, rs1_) = (r3(4), r3(9));
        if f3 == 0 {
            let imm = (bits(h, 12, 11) << 4) | (bits(h, 10, 7) << 6) | (bits(h, 6, 6) << 2) | (bits(h, 5, 5) << 3);
            return if imm != 0 { d("addi", rd_, 2, 0, imm as i64) } else { None };
        }
        let offd = ((bits(h, 12, 10) << 3) | (bits(h, 6, 5) << 6)) as i64;
        let offw = ((bits(h, 12, 10) << 3) | (bits(h, 6, 6) << 2) | (bits(h, 5, 5) << 6)) as i64;
        return match f3 {
            1 => d("fld", rd_, rs1_, 0, offd), 2 => d("lw", rd_, rs1_, 0, offw), 3 => d("ld", rd_, rs1_, 0, offd),
            5 => d("fsd", 0, rs1_, rd_, offd), 6 => d("sw", 0, rs1_, rd_, offw), 7 => d("sd", 0, rs1_, rd_, offd),
            _ => None,
        };
    }
    if op == 1 {
        let rd = bits(h, 11, 7); let imm6 = sx(((bits(h, 12, 12) << 5) | bits(h, 6, 2)) as u64, 6);
        return match f3 {
            0 => d("addi", rd, rd, 0, imm6),
            1 => if rd != 0 { d("addiw", rd, rd, 0, imm6) } else { None },
            2 => d("addi", rd, 0, 0, imm6),
            3 => {
                if rd == 2 {
                    let imm = sx(((bits(h, 12, 12) << 9) | (bits(h, 6, 6) << 4) | (bits(h, 5, 5) << 6) | (bits(h, 4, 3) << 7) | (bits(h, 2, 2) << 5)) as u64, 10);
                    if imm != 0 { d("addi", 2, 2, 0, imm) } else { None }
                } else if imm6 != 0 { d("lui", rd, 0, 0, imm6 << 12) } else { None }
            }
            4 => {
                let rd_ = r3(9); let f2 = bits(h, 11, 10); let sh = ((bits(h, 12, 12) << 5) | bits(h, 6, 2)) as i64;
                if f2 == 0 { return d("srli", rd_, rd_, 0, sh); }
                if f2 == 1 { return d("srai", rd_, rd_, 0, sh); }
                if f2 == 2 { return d("andi", rd_, rd_, 0, imm6); }
                let rs2_ = r3(4); let k = bits(h, 6, 5) as usize;
                if bits(h, 12, 12) == 0 { return d(["sub", "xor", "or", "and"][k], rd_, rd_, rs2_, 0); }
                if k < 2 { d(["subw", "addw"][k], rd_, rd_, rs2_, 0) } else { None }
            }
            5 => {
                let imm = sx(((bits(h, 12, 12) << 11) | (bits(h, 11, 11) << 4) | (bits(h, 10, 9) << 8) | (bits(h, 8, 8) << 10)
                    | (bits(h, 7, 7) << 6) | (bits(h, 6, 6) << 7) | (bits(h, 5, 3) << 1) | (bits(h, 2, 2) << 5)) as u64, 12);
                d("jal", 0, 0, 0, imm)
            }
            _ => {
                let imm = sx(((bits(h, 12, 12) << 8) | (bits(h, 11, 10) << 3) | (bits(h, 6, 5) << 6) | (bits(h, 4, 3) << 1) | (bits(h, 2, 2) << 5)) as u64, 9);
                d(if f3 == 6 { "beq" } else { "bne" }, 0, r3(9), 0, imm)
            }
        };
    }
    if op == 2 {
        let rd = bits(h, 11, 7); let rs2 = bits(h, 6, 2);
        match f3 {
            0 => return d("slli", rd, rd, 0, ((bits(h, 12, 12) << 5) | bits(h, 6, 2)) as i64),
            1 => return d("fld", rd, 2, 0, ((bits(h, 12, 12) << 5) | (bits(h, 6, 5) << 3) | (bits(h, 4, 2) << 6)) as i64),
            2 => return if rd != 0 { d("lw", rd, 2, 0, ((bits(h, 12, 12) << 5) | (bits(h, 6, 4) << 2) | (bits(h, 3, 2) << 6)) as i64) } else { None },
            3 => return if rd != 0 { d("ld", rd, 2, 0, ((bits(h, 12, 12) << 5) | (bits(h, 6, 5) << 3) | (bits(h, 4, 2) << 6)) as i64) } else { None },
            4 => {
                if bits(h, 12, 12) == 0 {
                    if rs2 == 0 { return if rd != 0 { d("jalr", 0, rd, 0, 0) } else { None }; }
                    return d("add", rd, 0, rs2, 0);
                }
                if rd == 0 && rs2 == 0 { return d("ebreak", 0, 0, 0, 0); }
                if rs2 == 0 { return d("jalr", 1, rd, 0, 0); }
                return d("add", rd, rd, rs2, 0);
            }
            _ => {}
        }
        let offd = ((bits(h, 12, 10) << 3) | (bits(h, 9, 7) << 6)) as i64;
        if f3 == 5 { return d("fsd", 0, 2, rs2, offd); }
        if f3 == 6 { return d("sw", 0, 2, rs2, ((bits(h, 12, 9) << 2) | (bits(h, 8, 7) << 6)) as i64); }
        if f3 == 7 { return d("sd", 0, 2, rs2, offd); }
    }
    None
}

fn xr(r: u32) -> String { if r == 0 { "0".into() } else { format!("x{r}") } }
fn fr_(r: u32) -> String { format!("f{r}") }
fn tgt(pc: u64, imm: i64) -> u64 { pc.wrapping_add(imm as u64) }

struct Elf<'a> { d: &'a [u8], entry: u64, phoff: u64, phentsize: u16, phnum: u16, ph: Vec<[u64; 7]>, sh: Vec<[u64; 10]> }
fn u16_(d: &[u8], o: usize) -> u64 { u16::from_le_bytes(d[o..o + 2].try_into().unwrap()) as u64 }
fn u32_(d: &[u8], o: usize) -> u64 { u32::from_le_bytes(d[o..o + 4].try_into().unwrap()) as u64 }
fn u64_(d: &[u8], o: usize) -> u64 { u64::from_le_bytes(d[o..o + 8].try_into().unwrap()) }
impl<'a> Elf<'a> {
    fn new(d: &'a [u8]) -> Result<Self, String> {
        if d.len() < 64 || &d[..4] != b"\x7fELF" || d[4] != 2 { return Err("not a 64-bit ELF".into()); }
        if u16_(d, 18) != 243 { return Err("not riscv".into()); }
        let entry = u64_(d, 24); let phoff = u64_(d, 32); let shoff = u64_(d, 40);
        let phentsize = u16_(d, 54) as u16; let phnum = u16_(d, 56) as u16; let shentsize = u16_(d, 58); let shnum = u16_(d, 60);
        let ph = (0..phnum as usize).map(|i| { let o = phoff as usize + i * phentsize as usize;
            [u32_(d, o), u32_(d, o + 4), u64_(d, o + 8), u64_(d, o + 16), u64_(d, o + 24), u64_(d, o + 32), u64_(d, o + 40)] }).collect();
        let sh = (0..shnum as usize).map(|i| { let o = shoff as usize + i * shentsize as usize;
            [u32_(d, o), u32_(d, o + 4), u64_(d, o + 8), u64_(d, o + 16), u64_(d, o + 24), u64_(d, o + 32), u32_(d, o + 40), u32_(d, o + 44), u64_(d, o + 48), u64_(d, o + 56)] }).collect();
        Ok(Elf { d, entry, phoff, phentsize, phnum, ph, sh })
    }
    /// (value, type, size) of each symbol with a section and a value
    fn symbols(&self) -> Vec<(u64, u64, u64)> {
        let mut out = Vec::new();
        for s in &self.sh {
            if s[1] != 2 { continue; }
            let (off, size, ent) = (s[4] as usize, s[5] as usize, s[9] as usize);
            if ent == 0 { continue; }
            for i in 0..size / ent {
                let o = off + i * ent;
                let info = self.d[o + 4] as u64; let shndx = u16_(self.d, o + 6); let value = u64_(self.d, o + 8); let sz = u64_(self.d, o + 16);
                if shndx != 0 && value != 0 { out.push((value, info & 15, sz)); }
            }
        }
        out
    }
}

/// The translation: the header every file includes, the main file (memory image, tables, the drivers) and
/// one file per chunk.
pub struct Output { pub header: String, pub main: String, pub chunks: Vec<String> }

struct Tr {
    ret_sites: HashMap<u64, Vec<u64>>,
    local_jt: HashMap<u64, BTreeSet<u64>>,
    fr: Vec<(u64, u64)>,
    inline: usize,
    inline_sfx_out: String,
    sfx: String,
    inline_ret: Option<u64>,
    code: BTreeMap<u64, (Option<Ins>, u64)>,
    leaves: HashMap<u64, Vec<u64>>,
    ret_ovr: Option<Vec<u64>>,
    back: HashSet<u64>,
}

impl Tr {
    fn func_of(&self, x: u64) -> Option<u64> {
        let k = self.fr.partition_point(|&(v, _)| v < x + 1);
        if k == 0 { return None; }
        let (v, s) = self.fr[k - 1];
        if v <= x && x < v.wrapping_add(s) { Some(v) } else { None }
    }

    fn emit(&mut self, pc: u64, ins: &Ins, size: u64, label: &dyn Fn(u64) -> bool, out: &mut String) {
        let Ins { n, rd, rs1, rs2, rs3, imm, rm } = ins.clone();
        let (rd, rs1, rs2, rs3, imm, rm) = (rd, rs1, rs2, rs3, imm, rm);
        let n = n.as_str();
        let nxt = pc + size;
        let w = |out: &mut String, e: String| if rd != 0 { let _ = write!(out, "x{rd}=(u64)({e});"); };
        let ws = |out: &mut String, e: String| if rd != 0 { let _ = write!(out, "x{rd}=(u64)(i64)(i32)({e});"); };
        let (a, b) = (xr(rs1), xr(rs2));
        let ea = format!("({a}+(u64){imm}LL)");
        let jump = |s: &Tr, t: u64| -> String {
            if label(t) && s.back.contains(&t) {
                return format!("{{if(UNLIKELY(++budget==0)){{pc=0x{t:x}ULL;goto out;}} goto L{t:x};}}");
            }
            if label(t) { format!("goto L{t:x}{};", s.sfx) } else { format!("{{pc=0x{t:x}ULL;goto dispatch;}}") }
        };
        let t = tgt(pc, imm);
        let is_ret = rd == 0 && rs1 == 1 && imm == 0;
        if n == "lui" { w(out, format!("{imm}LL")); }
        else if n == "auipc" { w(out, format!("0x{t:x}ULL")); }
        else if n == "jalr" && is_ret && self.inline_ret.is_some() {
            let _ = write!(out, "goto L{:x}{};", self.inline_ret.unwrap(), self.inline_sfx_out);
        } else if n == "jal" && rd == 1 && self.leaves.get(&t).map_or(false, |b| !b.is_empty() && b.len() <= self.inline) && self.inline_ret.is_none() {
            let body = self.leaves[&t].clone();
            let fl: HashSet<u64> = body.iter().copied().collect();
            let saved = (self.sfx.clone(), self.inline_ret);
            self.inline_sfx_out = self.sfx.clone();
            self.inline_ret = Some(nxt); self.sfx = format!("_{pc:x}");
            let _ = write!(out, "x1=0x{nxt:x}ULL;");
            let lab2 = |q: u64| fl.contains(&q);
            for q in body.iter().copied() {
                let _ = write!(out, "L{q:x}{}:", self.sfx);
                let (d2, sz2) = self.code[&q].clone();
                self.emit(q, d2.as_ref().unwrap(), sz2, &lab2, out);
            }
            out.push_str("trap(0,\"fell out of an inlined leaf\");");
            self.sfx = saved.0; self.inline_ret = saved.1;
        } else if n == "jal" && rd == 1 && !(self.leaves.contains_key(&t) && label(t)) {
            let _ = write!(out, "x1=0x{nxt:x}ULL; SAVEC; pc=rv_call(0x{t:x}ULL,0x{nxt:x}ULL,x2); LOADC; if(UNLIKELY(exiting)){{pc=0;goto out;}}");
        } else if n == "jal" {
            if rd != 0 { let _ = write!(out, "x{rd}=0x{nxt:x}ULL;"); }
            out.push_str(&jump(self, t));
        } else if n == "jalr" && rd == 1 {
            let _ = write!(out, "{{u64 t=({a}+(u64){imm}LL)&~1ULL; x1=0x{nxt:x}ULL; SAVEC; pc=rv_call(t,0x{nxt:x}ULL,x2); LOADC; if(UNLIKELY(exiting)){{pc=0;goto out;}}}}");
        } else if n == "jalr" && is_ret && self.ret_ovr.is_some() {
            out.push_str("switch(x1){");
            for r in self.ret_ovr.as_ref().unwrap() { let _ = write!(out, "case 0x{r:x}ULL: goto L{r:x};"); }
            out.push_str("default: pc=x1&~1ULL; goto dispatch;}");
        } else if n == "jalr" && is_ret && self.ret_sites.get(&pc).map_or(false, |v| !v.is_empty()) {
            out.push_str("switch(x1){");
            for r in &self.ret_sites[&pc] { let _ = write!(out, "case 0x{r:x}ULL: goto L{r:x};"); }
            out.push_str("default: pc=x1&~1ULL; goto dispatch;}");
        } else if n == "jalr" && rd == 0 && !(rs1 == 1 && imm == 0)
            && self.func_of(pc).and_then(|f| self.local_jt.get(&f)).map_or(false, |vs| !vs.is_empty() && vs.iter().all(|&v| label(v))) {
            let vs = self.local_jt[&self.func_of(pc).unwrap()].clone();
            let _ = write!(out, "pc=({a}+(u64){imm}LL)&~1ULL; switch(pc){{");
            for v in vs { let _ = write!(out, "case 0x{v:x}ULL: goto L{v:x}{};", self.sfx); }
            out.push_str("default: goto dispatch;}");
        } else if n == "jalr" {
            let _ = write!(out, "pc=({a}+(u64){imm}LL)&~1ULL;");
            if rd != 0 { let _ = write!(out, "x{rd}=0x{nxt:x}ULL;"); }
            out.push_str("goto dispatch;");
        } else if BRANCHES.contains(&n) {
            let c = match n { "beq" => format!("{a}=={b}"), "bne" => format!("{a}!={b}"), "blt" => format!("(i64){a}<(i64){b}"),
                "bge" => format!("(i64){a}>=(i64){b}"), "bltu" => format!("{a}<{b}"), _ => format!("{a}>={b}") };
            let _ = write!(out, "if({c}) {}", jump(self, t));
        } else if let Some(ty) = match n { "lb" => Some("i8"), "lh" => Some("i16"), "lw" => Some("i32"), "ld" => Some("u64"), "lbu" => Some("u8"), "lhu" => Some("u16"), "lwu" => Some("u32"), _ => None } {
            if rd != 0 { let _ = write!(out, "x{rd}=(u64)(i64)LD({ty},{ea});"); } else { let _ = write!(out, "(void)LD({ty},{ea});"); }
        } else if let Some(ty) = match n { "sb" => Some("u8"), "sh" => Some("u16"), "sw" => Some("u32"), "sd" => Some("u64"), _ => None } {
            let _ = write!(out, "ST({ty},{ea},{b});");
        } else {
            match n {
                "addi" => w(out, format!("{a}+(u64){imm}LL")),
                "slti" => w(out, format!("(i64){a}<{imm}LL")),
                "sltiu" => w(out, format!("{a}<(u64){imm}LL")),
                "xori" => w(out, format!("{a}^(u64){imm}LL")),
                "ori" => w(out, format!("{a}|(u64){imm}LL")),
                "andi" => w(out, format!("{a}&(u64){imm}LL")),
                "slli" => w(out, format!("{a}<<{imm}")),
                "srli" => w(out, format!("{a}>>{imm}")),
                "srai" => w(out, format!("(i64){a}>>{imm}")),
                "addiw" => ws(out, format!("(u32){a}+(u32){imm}")),
                "slliw" => ws(out, format!("(u32){a}<<{imm}")),
                "srliw" => ws(out, format!("(u32){a}>>{imm}")),
                "sraiw" => ws(out, format!("(i32){a}>>{imm}")),
                "add" => w(out, format!("{a}+{b}")),
                "sub" => w(out, format!("{a}-{b}")),
                "sll" => w(out, format!("{a}<<({b}&63)")),
                "slt" => w(out, format!("(i64){a}<(i64){b}")),
                "sltu" => w(out, format!("{a}<{b}")),
                "xor" => w(out, format!("{a}^{b}")),
                "srl" => w(out, format!("{a}>>({b}&63)")),
                "sra" => w(out, format!("(i64){a}>>({b}&63)")),
                "or" => w(out, format!("{a}|{b}")),
                "and" => w(out, format!("{a}&{b}")),
                "mul" => w(out, format!("{a}*{b}")),
                "mulh" => w(out, format!("(u64)(((__int128)(i64){a}*(__int128)(i64){b})>>64)")),
                "mulhsu" => w(out, format!("(u64)(((__int128)(i64){a}*(__int128)(unsigned __int128){b})>>64)")),
                "mulhu" => w(out, format!("(u64)(((unsigned __int128){a}*(unsigned __int128){b})>>64)")),
                "div" => w(out, format!("DIV({a},{b})")),
                "divu" => w(out, format!("({b}?{a}/{b}:~0ULL)")),
                "rem" => w(out, format!("REM({a},{b})")),
                "remu" => w(out, format!("({b}?{a}%{b}:{a})")),
                "addw" => ws(out, format!("(u32){a}+(u32){b}")),
                "subw" => ws(out, format!("(u32){a}-(u32){b}")),
                "sllw" => ws(out, format!("(u32){a}<<({b}&31)")),
                "srlw" => ws(out, format!("(u32){a}>>({b}&31)")),
                "sraw" => ws(out, format!("(i32){a}>>({b}&31)")),
                "mulw" => ws(out, format!("(u32){a}*(u32){b}")),
                "divw" => ws(out, format!("DIVW({a},{b})")),
                "divuw" => ws(out, format!("((u32){b}?(u32){a}/(u32){b}:~0U)")),
                "remw" => ws(out, format!("REMW({a},{b})")),
                "remuw" => ws(out, format!("((u32){b}?(u32){a}%(u32){b}:(u32){a})")),
                "fence" => {}
                "ecall" => out.push_str("x10=SYS(x17,x10,x11,x12,x13,x14,x15); if(UNLIKELY(exiting)) {pc=0;goto out;}"),
                "ebreak" => { let _ = write!(out, "trap(0x{pc:x}ULL,\"ebreak\");"); }
                "csr" => {
                    let f3 = rm; let csr = imm & 0xfff;
                    let src = if f3 < 4 { xr(rs1) } else { rs1.to_string() };
                    let cond = match f3 & 3 { 2 | 3 => format!("if({rs1})"), _ => String::new() };
                    let val = match f3 & 3 { 1 => src.clone(), 2 => format!("o|{src}"), 3 => format!("o&~(u64){src}"), _ => panic!("csr") };
                    let _ = write!(out, "{{u64 o=CSR_R({csr}); {cond}CSR_W({csr},{val}); {}}}", if rd != 0 { format!("x{rd}=o;") } else { String::new() });
                }
                _ if n.starts_with("lr.") || n.starts_with("sc.") || n.starts_with("amo") => {
                    let wd = n.ends_with(".w"); let t = if wd { "i32" } else { "u64" }; let op = n.split('.').next().unwrap();
                    let ext = if wd { "(u64)(i64)" } else { "(u64)" };
                    if op == "lr" { w(out, format!("{ext}LD({t},{a})")); }
                    else if op == "sc" { let _ = write!(out, "ST({t},{a},{b});"); w(out, "0".into()); }
                    else {
                        let v = match op { "amoswap" => "B", "amoadd" => "O+B", "amoxor" => "O^B", "amoand" => "O&B", "amoor" => "O|B",
                            "amomin" => "((S)O<(S)B?O:B)", "amomax" => "((S)O>(S)B?O:B)", "amominu" => "(O<B?O:B)", "amomaxu" => "(O>B?O:B)", _ => panic!("amo") };
                        let u = if wd { "u32" } else { "u64" }; let s = if wd { "i32" } else { "i64" };
                        let _ = write!(out, "{{{u} O=({u})LD({t},{a}), B=({u}){b}; ST({t},{a},({})); {}}}", v.replace("(S)", &format!("({s})")),
                            if rd != 0 { format!("x{rd}={ext}({s})O;") } else { String::new() });
                    }
                }
                "flw" => { let _ = write!(out, "{}=BOX(LD(u32,{ea}));", fr_(rd)); }
                "fld" => { let _ = write!(out, "{}=LD(u64,{ea});", fr_(rd)); }
                "fsw" | "fsd" => { let _ = write!(out, "ST({},{ea},{});", if n == "fsw" { "u32" } else { "u64" }, fr_(rs2)); }
                _ => self.emit_float(n, rd, rs1, rs2, rs3, rm, &a, out),
            }
        }
    }

    fn emit_float(&self, n: &str, rd: u32, rs1: u32, rs2: u32, rs3: u32, rm: u32, a: &str, out: &mut String) {
        let w = |out: &mut String, e: String| if rd != 0 { let _ = write!(out, "x{rd}=(u64)({e});"); };
        let (fa, fb, fc) = (fr_(rs1), fr_(rs2), fr_(rs3));
        let tail = if n.len() >= 2 { &n[n.len() - 2..] } else { n };
        let base = n.split('.').next().unwrap();
        let parts: Vec<&str> = n.split('.').collect();
        let arith = ["fadd", "fsub", "fmul", "fdiv", "fsqrt", "fmin", "fmax", "fsgnj", "fsgnjn", "fsgnjx", "fmadd", "fmsub", "fnmsub", "fnmadd"];
        if (tail == ".s" || tail == ".d") && arith.contains(&base) {
            let s = n.ends_with(".s");
            let g = |r: &str| if s { format!("FS({r})") } else { format!("FD({r})") };
            let (ga, gb, gc) = (g(&fa), g(&fb), g(&fc));
            let mm = if s { "F" } else { "D" };
            let x = if s { "S" } else { "D" };   // (the operations that round take the instruction's rm: rv64.h)
            let e = match base {
                "fadd" => Some(format!("FADD_{x}({ga},{gb},{rm})")), "fsub" => Some(format!("FSUB_{x}({ga},{gb},{rm})")),
                "fmul" => Some(format!("FMUL_{x}({ga},{gb},{rm})")), "fdiv" => Some(format!("FDIV_{x}({ga},{gb},{rm})")),
                "fsqrt" => Some(format!("FSQRT_{x}({ga},{rm})")),
                "fmin" => Some(format!("FMIN{mm}({ga},{gb})")), "fmax" => Some(format!("FMAX{mm}({ga},{gb})")),
                "fmadd" => Some(format!("FMA_{x}({ga},{gb},{gc},{rm})")), "fmsub" => Some(format!("FMA_{x}({ga},{gb},-{gc},{rm})")),
                "fnmsub" => Some(format!("FMA_{x}(-{ga},{gb},{gc},{rm})")), "fnmadd" => Some(format!("FMA_{x}(-{ga},{gb},-{gc},{rm})")),
                _ => None,
            };
            if let Some(e) = e {
                let _ = write!(out, "{}={}({e});", fr_(rd), if s { "PS" } else { "PD" });
            } else if s {
                let (ua, ub) = (format!("(u32)UNBOX({fa})"), format!("(u32)UNBOX({fb})"));
                let v = match base { "fsgnj" => format!("({ua}&0x7fffffffu)|({ub}&0x80000000u)"), "fsgnjn" => format!("({ua}&0x7fffffffu)|(~{ub}&0x80000000u)"),
                    _ => format!("{ua}^({ub}&0x80000000u)") };
                let _ = write!(out, "{}=BOX({v});", fr_(rd));
            } else {
                let m = "0x8000000000000000ULL";
                let v = match base { "fsgnj" => format!("({fa}&~{m})|({fb}&{m})"), "fsgnjn" => format!("({fa}&~{m})|(~{fb}&{m})"), _ => format!("{fa}^({fb}&{m})") };
                let _ = write!(out, "{}={v};", fr_(rd));
            }
        } else if ["fle.s", "flt.s", "feq.s", "fle.d", "flt.d", "feq.d"].contains(&n) {
            let g = if n.ends_with(".s") { "FS" } else { "FD" };
            let o = match &n[..3] { "fle" => "<=", "flt" => "<", _ => "==" };
            w(out, format!("{g}({fa}){o}{g}({fb})"));
        } else if n.starts_with("fcvt.") && matches!(n.as_bytes().get(5), Some(b'w') | Some(b'l')) && (tail == ".s" || tail == ".d") {
            let g = if n.ends_with(".s") { "FS" } else { "FD" };
            let f = match parts[1] { "w" => "CVT_W", "wu" => "CVT_WU", "l" => "CVT_L", _ => "CVT_LU" };
            w(out, format!("{f}((double){g}({fa}),{rm})"));
        } else if (n.starts_with("fcvt.s.") || n.starts_with("fcvt.d.")) && parts.len() > 2 && ["w", "wu", "l", "lu"].contains(&parts[2]) {
            let s = n.starts_with("fcvt.s");
            let v = match (s, parts[2]) {   // (a 32-bit integer is exact in a double)
                (true, "w") => format!("PS(CVT_S_L((i64)(i32){a},{rm}))"), (true, "wu") => format!("PS(CVT_S_L((i64)(u32){a},{rm}))"),
                (true, "l") => format!("PS(CVT_S_L((i64){a},{rm}))"), (true, _) => format!("PS(CVT_S_LU((u64){a},{rm}))"),
                (false, "w") => format!("PD((double)(i32){a})"), (false, "wu") => format!("PD((double)(u32){a})"),
                (false, "l") => format!("PD(CVT_D_L((i64){a},{rm}))"), (false, _) => format!("PD(CVT_D_LU((u64){a},{rm}))"),
            };
            let _ = write!(out, "{}={v};", fr_(rd));
        } else {
            match n {
                "fcvt.s.d" => { let _ = write!(out, "{}=PS(CVT_S_D(FD({fa}),{rm}));", fr_(rd)); }
                "fcvt.d.s" => { let _ = write!(out, "{}=PD((double)FS({fa}));", fr_(rd)); }
                "fmv.x.w" => w(out, format!("(i64)(i32)(u32){fa}")),
                "fmv.x.d" => w(out, fa.clone()),
                "fmv.w.x" => { let _ = write!(out, "{}=BOX((u32){a});", fr_(rd)); }
                "fmv.d.x" => { let _ = write!(out, "{}={a};", fr_(rd)); }
                "fclass.s" => w(out, format!("FCLASS_S(UNBOX({fa}))")),
                "fclass.d" => w(out, format!("FCLASS_D({fa})")),
                _ => panic!("rv64: no emitter for {n}"),
            }
        }
    }
}

/// The registers (x1..x31, f0..f31) a chunk's text names: `\bx(\d+)\b`, `\bf(\d+)\b`
fn regs_named(txt: &str, c: u8, x: bool) -> Vec<u32> {
    let s = txt.as_bytes();
    let word = |b: u8| b.is_ascii_alphanumeric() || b == b'_';
    let mut set = BTreeSet::new();
    let mut i = 0;
    while i < s.len() {
        if s[i] == c && (i == 0 || !word(s[i - 1])) {
            let mut j = i + 1;
            while j < s.len() && s[j].is_ascii_digit() { j += 1; }
            if j > i + 1 && (j == s.len() || !word(s[j])) {
                if let Ok(v) = txt[i + 1..j].parse::<u64>() {
                    if (if x { v > 0 } else { true }) && v < 32 { set.insert(v as u32); }
                }
            }
            i = j.max(i + 1);
        } else { i += 1; }
    }
    set.into_iter().collect()
}

fn env_num(k: &str, d: usize) -> usize { std::env::var(k).ok().and_then(|v| v.parse().ok()).unwrap_or(d) }

/// Translates the riscv64 ELF `data`. `rt_header` is the runtime's header the generated header includes.
pub fn translate(data: &[u8], rt_header: &str, prog_header: &str) -> Result<Output, String> {
    let e = Elf::new(data)?;
    let loads: Vec<[u64; 7]> = e.ph.iter().filter(|p| p[0] == 1).copied().collect();
    let mut code: BTreeMap<u64, (Option<Ins>, u64)> = BTreeMap::new();
    let mut order: Vec<u64> = Vec::new(); // the decoding order (Python's dict order)
    let mut texts = Vec::new();
    for p in &loads {
        if p[1] & 1 == 0 { continue; }
        let (off, va, fsz) = (p[2], p[3], p[5]);
        texts.push((va, va + fsz));
        let mut pc = va;
        while pc + 2 <= va + fsz {
            let o = (off + pc - va) as usize;
            let h = u16_(data, o) as u32;
            let (d, sz) = if h & 3 == 3 {
                if pc + 4 > va + fsz { break; }
                (dec32(u32_(data, o) as u32), 4)
            } else { (dec16(h), 2) };
            if !code.contains_key(&pc) { order.push(pc); }
            code.insert(pc, (d, sz));
            pc += sz;
        }
    }
    if texts.is_empty() { return Err("no executable segment".into()); }
    let lo = texts.iter().map(|t| t.0).min().unwrap(); let hi = texts.iter().map(|t| t.1).max().unwrap();
    // auipc r / jalr rd, imm(r): a far call or jump to a known address (the linker did not relax it to jal)
    let ps: Vec<u64> = code.keys().copied().collect();
    for i in 0..ps.len().saturating_sub(1) {
        let (d, _) = code[&ps[i]].clone(); let (d2, sz2) = code[&ps[i + 1]].clone();
        if let (Some(d), Some(d2)) = (d, d2) {
            if d.n == "auipc" && d.rd != 0 && d2.n == "jalr" && d2.rs1 == d.rd {
                let t = ps[i].wrapping_add(d.imm as u64).wrapping_add(d2.imm as u64) & !1;
                code.insert(ps[i + 1], (Some(Ins { n: "jal".into(), rd: d2.rd, rs1: 0, rs2: 0, rs3: 0, imm: t.wrapping_sub(ps[i + 1]) as i64, rm: 0 }), sz2));
            }
        }
    }
    let syms = e.symbols();
    let mut disp: BTreeSet<u64> = BTreeSet::new(); disp.insert(e.entry);
    let stripped = !syms.iter().any(|s| s.1 == 2);
    for &(v, t, _) in &syms { if lo <= v && v < hi && (t == 2 || stripped) { disp.insert(v); } }
    let mut direct: HashSet<u64> = HashSet::new();
    for (&pc, (d, sz)) in &code {
        let Some(d) = d else { continue };
        if (d.n == "jal" || d.n == "jalr") && d.rd != 0 && d.rd != 1 { disp.insert(pc + sz); }
        if d.n == "jal" || BRANCHES.contains(&d.n.as_str()) { direct.insert(tgt(pc, d.imm)); }
    }
    let mut fr: Vec<(u64, u64)> = syms.iter().filter(|s| s.1 == 2 && s.2 != 0 && code.contains_key(&s.0)).map(|s| (s.0, s.2)).collect();
    fr.sort();
    let mut tr = Tr { ret_sites: HashMap::new(), local_jt: HashMap::new(), fr, inline: 0, inline_sfx_out: String::new(), sfx: String::new(),
        inline_ret: None, code: BTreeMap::new(), leaves: HashMap::new(), ret_ovr: None, back: HashSet::new() };
    // code addresses in data: function pointers (entries), or jump-table cases inside a function: those only
    // that function's own indirect jumps reach, through a switch of its own (keeps its loops reducible)
    let mut found: BTreeSet<u64> = BTreeSet::new();
    for p in &loads {
        if p[1] & 1 != 0 { continue; }
        let (off, fsz) = (p[2] as i64, p[5] as i64);
        let mut i = 0i64;
        while i < fsz - 7 {
            let o = (off + i) as usize;
            let v = u64_(data, o); if lo <= v && v < hi && code.contains_key(&v) { found.insert(v); }
            let v = u32_(data, o); if lo <= v && v < hi && code.contains_key(&v) { found.insert(v); }
            i += 4;
        }
    }
    for &v in &found {
        match tr.func_of(v) {
            Some(f) if f != v && !stripped => { tr.local_jt.entry(f).or_default().insert(v); }
            _ => { disp.insert(v); }
        }
    }
    // pairs auipc rX / addi rX,rX (function pointers made in code)
    let pcs: Vec<u64> = code.keys().copied().collect();
    for i in 0..pcs.len().saturating_sub(1) {
        let pc = pcs[i];
        let d = &code[&pc].0; let d2 = &code[&pcs[i + 1]].0;
        if let (Some(d), Some(d2)) = (d, d2) {
            if (d.n == "auipc" || d.n == "lui") && (d2.n == "addi" || d2.n == "addiw") && d2.rs1 == d.rd {
                let v = (if d.n == "auipc" { pc } else { 0 }).wrapping_add(d.imm as u64).wrapping_add(d2.imm as u64);
                if code.contains_key(&v) { disp.insert(v); }
            }
        }
        // stripped binaries: whatever follows an unconditional jump or a return may be a function
        if stripped { if let Some(d) = d { if (d.n == "jalr" || d.n == "jal") && d.rd == 0 { disp.insert(pcs[i + 1]); } } }
    }
    let mut disp: BTreeSet<u64> = disp.into_iter().filter(|p| code.contains_key(p)).collect();
    let mut labels: HashSet<u64> = disp.iter().copied().collect();
    labels.extend(direct.iter().filter(|t| code.contains_key(t)));
    for vs in tr.local_jt.values() { labels.extend(vs.iter().copied()); }
    let mut out: Vec<String> = Vec::new();
    out.push(format!("#include \"{rt_header}\""));
    // memory image
    let mut segs = Vec::new();
    for (i, p) in loads.iter().enumerate() {
        let (off, va, fsz, msz) = (p[2] as usize, p[3], p[5] as usize, p[6]);
        let mut s = format!("static const unsigned char seg{i}[{}] = {{", fsz.max(1));
        let mut first = true;
        for x in &data[off..off + fsz] { if !first { s.push(','); } first = false; let _ = write!(s, "{x}"); }
        s.push_str("};");
        out.push(s);
        segs.push(format!("{{0x{va:x}ULL,seg{i},{fsz},{msz}}}"));
    }
    out.push(format!("const struct rv_seg rv_segs[] = {{{}}};", segs.join(",")));
    out.push(format!("const int rv_nsegs = {};", segs.len()));
    let ph = e.phoff;
    let phva = loads.iter().find(|p| p[2] <= ph && ph < p[2] + p[5]).map_or(0, |p| p[3] + ph - p[2]);
    out.push(format!("const u64 rv_entry = 0x{:x}ULL, rv_phdr = 0x{phva:x}ULL; const int rv_phnum = {}, rv_phent = {};", e.entry, e.phnum, e.phentsize));
    let chunk_max = env_num("RV2C_CHUNK", 600);
    let budget = std::env::var("RV2C_BUDGET").ok().as_deref() == Some("1");
    let mut starts: HashSet<u64> = syms.iter().filter(|s| s.1 == 2).map(|s| s.0).collect();
    starts.insert(e.entry);
    if stripped {
        for i in 1..pcs.len() {
            if let Some(d) = &code[&pcs[i - 1]].0 { if (d.n == "jal" || d.n == "jalr") && d.rd == 0 { starts.insert(pcs[i]); } }
        }
    }
    let mut chunks: Vec<Vec<u64>> = vec![vec![]];
    for &pc in &pcs {
        if starts.contains(&pc) && chunks.last().unwrap().len() >= chunk_max { chunks.push(vec![]); }
        chunks.last_mut().unwrap().push(pc);
    }
    let mut chunk_of: HashMap<u64, usize> = HashMap::new();
    for (ci, c) in chunks.iter().enumerate() { for &pc in c { chunk_of.insert(pc, ci); } }
    // small leaf functions (no calls, branches only inside, returns through ra) are copied into every chunk
    // that calls them, so a call to memcpy and the like does not leave the chunk
    let leaf_max = env_num("RV2C_LEAF", 160);
    let mut leaves: HashMap<u64, Vec<u64>> = HashMap::new();
    let mut leaf_order: Vec<u64> = Vec::new();
    for &(v, t, size) in &syms {
        if t != 2 || size == 0 || !code.contains_key(&v) { continue; }
        let a = pcs.partition_point(|&p| p < v); let b = pcs.partition_point(|&p| p < v.wrapping_add(size));
        let body: Vec<u64> = pcs[a..b.max(a)].to_vec();
        let mut ok = !body.is_empty() && body.len() <= leaf_max;
        if ok {
            for &p in &body {
                let Some(d) = &code[&p].0 else { ok = false; break };
                if d.n == "ecall" || (d.n == "jal" && d.rd != 0) { ok = false; break; }
                if d.n == "jalr" && !(d.rd == 0 && d.rs1 == 1 && d.imm == 0) { ok = false; break; }
                if d.n == "jal" || BRANCHES.contains(&d.n.as_str()) {
                    let tt = tgt(p, d.imm);
                    if !(v <= tt && tt < v.wrapping_add(size)) { ok = false; break; }
                }
            }
        }
        if ok { if !leaves.contains_key(&v) { leaf_order.push(v); } leaves.insert(v, body); }
    }
    let mut callers: HashMap<u64, Vec<u64>> = HashMap::new();
    for &pc in &order {
        let (d, sz) = &code[&pc];
        if let Some(d) = d { if d.n == "jal" && d.rd == 1 { callers.entry(tgt(pc, d.imm)).or_default().push(pc + sz); } }
    }
    tr.leaves = leaves.clone();
    tr.code = code.clone();
    tr.inline = env_num("RV2C_INLINE", 48);
    for f in &leaf_order { if let Some(rs) = callers.get(f) { labels.extend(rs.iter().filter(|r| code.contains_key(r))); } }
    for f in &leaf_order {
        let body = &leaves[f];
        let rs: Vec<u64> = callers.get(f).map_or(vec![], |v| v.iter().copied().filter(|r| code.contains_key(r) && chunk_of.get(r) == chunk_of.get(f)).collect());
        for &pc in body {
            let d = code[&pc].0.as_ref().unwrap();
            if !rs.is_empty() && d.n == "jalr" && d.rd == 0 && d.rs1 == 1 && d.imm == 0 {
                tr.ret_sites.insert(pc, rs.clone());
                labels.extend(rs.iter().copied());
            }
        }
    }
    for (&pc, (d, _)) in &code {
        if let Some(d) = d {
            if d.n == "jal" || BRANCHES.contains(&d.n.as_str()) {
                let t = tgt(pc, d.imm);
                if budget && t <= pc && code.contains_key(&t) && chunk_of[&t] == chunk_of[&pc] { tr.back.insert(t); disp.insert(t); }
            }
        }
    }
    if std::env::var_os("RV2C_EXPERIMENT_NORET").is_some() {
        let covered: HashSet<u64> = tr.ret_sites.values().flatten().copied().collect();
        disp.retain(|p| !covered.contains(p));
    }
    // a direct branch into another chunk goes through that chunk's dispatch
    for (&pc, (d, _)) in &code {
        if let Some(d) = d {
            if d.n == "jal" || BRANCHES.contains(&d.n.as_str()) {
                let t = tgt(pc, d.imm);
                if code.contains_key(&t) && chunk_of[&t] != chunk_of[&pc] { disp.insert(t); }
            }
        }
    }
    let dl: Vec<u64> = disp.iter().copied().collect();
    let idx: HashMap<u64, usize> = dl.iter().enumerate().map(|(i, &p)| (p, i + 1)).collect();
    let span = ((hi - lo) / 2 + 1) as usize;
    let mut tab = vec![0usize; span]; let mut ctab = vec![0usize; span];
    for &p in &dl { tab[((p - lo) / 2) as usize] = idx[&p]; ctab[((p - lo) / 2) as usize] = chunk_of[&p] + 1; }
    let ty = if dl.len() < 65535 { "unsigned short" } else { "unsigned int" };
    let join = |v: &[usize]| { let mut s = String::with_capacity(v.len() * 2); for (i, x) in v.iter().enumerate() { if i > 0 { s.push(','); } let _ = write!(s, "{x}"); } s };
    out.push(format!("const {ty} rv_tab[{span}] = {{{}}};", join(&tab)));
    out.push(format!("static const unsigned short rv_ctab[{span}] = {{{}}};", join(&ctab)));
    out.push("struct rv_regs R;".into());
    let hdr = [format!("#include \"{rt_header}\""), "struct rv_regs { u64 x[32], f[32]; };".into(), "extern struct rv_regs R;".into(),
        format!("extern const {ty} rv_tab[{span}];"), "u64 rv_call(u64 pc, u64 ret, u64 sp);".into(), format!("#define LO 0x{lo:x}ULL"), format!("#define SPAN {}ULL", hi - lo)];
    let mut files: Vec<String> = Vec::new();
    let sregs: HashSet<u32> = [8, 9].into_iter().chain(18..28).collect();
    let callx = std::env::var("RV2C_CALLX").ok().filter(|v| !v.is_empty());
    let loadc_save = std::env::var("RV2C_CALLX").map_or(true, |v| v == "save");
    let mut copies = 0;
    for (ci, c) in chunks.iter().enumerate() {
        let mut body: Vec<String> = Vec::new();
        let mut mine: HashSet<u64> = c.iter().copied().collect();
        for &pc in c {
            if let Some(d) = &code[&pc].0 { if d.n == "jal" && d.rd == 1 { let t = tgt(pc, d.imm); if leaves.contains_key(&t) { mine.insert(t); } } }
        }
        let lab = |t: u64| (labels.contains(&t) || leaves.contains_key(&t)) && mine.contains(&t);
        for &pc in c {
            let (d, sz) = &code[&pc];
            if labels.contains(&pc) { body.push(format!("L{pc:x}:")); }
            let Some(d) = d else { body.push(format!("trap(0x{pc:x}ULL,\"undecoded\");")); continue };
            let mut b = String::new();
            tr.emit(pc, d, *sz, &lab, &mut b);
            body.push(b);
        }
        let last = *c.last().unwrap();
        body.push(format!("pc=0x{:x}ULL; goto out;", last + code[&last].1));
        let mut calls: BTreeMap<u64, Vec<u64>> = BTreeMap::new();
        for &pc in c {
            if let Some(d) = &code[&pc].0 {
                if d.n == "jal" && d.rd == 1 { let t = tgt(pc, d.imm); if leaves.contains_key(&t) && chunk_of[&t] != ci { calls.entry(t).or_default().push(pc + code[&pc].1); } }
            }
        }
        for (f, sites) in &calls {
            tr.ret_ovr = Some(sites.clone());
            let fl: HashSet<u64> = leaves[f].iter().copied().collect();
            let lab2 = |t: u64| labels.contains(&t) && fl.contains(&t);
            body.push(format!("L{f:x}: /* copy of a leaf function */"));
            for &pc in &leaves[f] {
                let (d, sz) = &code[&pc];
                if labels.contains(&pc) && pc != *f { body.push(format!("L{pc:x}:")); }
                let mut b = String::new(); tr.emit(pc, d.as_ref().unwrap(), *sz, &lab2, &mut b); body.push(b);
            }
            body.push("trap(0,\"fell out of a leaf copy\");".into());
        }
        tr.ret_ovr = None;
        copies += calls.len();
        let txt = body.join("\n");
        let xs = regs_named(&txt, b'x', true); let fs = regs_named(&txt, b'f', false);
        let mut o: Vec<String> = Vec::new();
        let save = |xs: &[u32], fs: &[u32]| { let mut s = String::new(); for i in xs { let _ = write!(s, "R.x[{i}]=x{i};"); } for i in fs { let _ = write!(s, "R.f[{i}]=f{i};"); } s.push_str("(void)0"); s };
        let load = |xs: &[u32], fs: &[u32]| { let mut s = String::new(); for i in xs { let _ = write!(s, "x{i}=R.x[{i}];"); } for i in fs { let _ = write!(s, "f{i}=R.f[{i}];"); } s.push_str("(void)0"); s };
        o.push(format!("#define SAVE {}", save(&xs, &fs)));
        o.push(format!("#define LOAD {}", load(&xs, &fs)));
        // around a call, by the psABI: the callee reads ra, sp, gp, tp and the argument registers, and gives back
        // a0/a1 and fa0/fa1 (and tp/gp: musl sets tp in a function); it keeps s0-s11
        let (cx, cf): (Vec<u32>, Vec<u32>) = if callx.is_some() {
            (xs.iter().copied().filter(|i| !sregs.contains(i)).collect(), fs.iter().copied().filter(|i| !sregs.contains(i)).collect())
        } else {
            (xs.iter().copied().filter(|&i| (1..=4).contains(&i) || (10..=17).contains(&i)).collect(), fs.iter().copied().filter(|&i| (10..=17).contains(&i)).collect())
        };
        o.push(format!("#define SAVEC {}", save(&cx, &cf)));
        let lx: Vec<u32> = xs.iter().copied().filter(|&i| if loadc_save { [3, 4, 10, 11].contains(&i) } else { !sregs.contains(&i) }).collect();
        let lf: Vec<u32> = fs.iter().copied().filter(|&i| i == 10 || i == 11).collect();
        o.push(format!("#define LOADC {}", load(&lx, &lf)));
        o.push(format!("u64 c{ci}(u64 pc) {{"));
        if !xs.is_empty() { o.push(format!("u64 {};", xs.iter().map(|i| format!("x{i}=R.x[{i}]")).collect::<Vec<_>>().join(","))); }
        if !fs.is_empty() { o.push(format!("u64 {};", fs.iter().map(|i| format!("f{i}=R.f[{i}]")).collect::<Vec<_>>().join(","))); }
        o.push("u32 budget=0xfff00000u; (void)budget;".into());
        o.push("dispatch:".into());
        if budget { o.push("if(UNLIKELY(++budget==0)) goto out;".into()); }
        o.push("{ u64 o=pc-LO; unsigned k = (o < SPAN && !(o & 1)) ? rv_tab[o >> 1] : 0;".into());
        o.push("switch(k){".into());
        for p in &dl { if mine.contains(p) { o.push(format!("case {}: goto L{p:x};", idx[p])); } }
        o.push("default: goto out; } }".into());
        o.push(txt);
        o.push("out:".into());
        o.push("SAVE; return pc; }".into());
        for m in ["SAVE", "LOAD", "SAVEC", "LOADC"] { o.push(format!("#undef {m}")); }
        files.push(format!("#include \"{prog_header}\"\n{}\n", o.join("\n")));
    }
    for ci in 0..chunks.len() { out.push(format!("u64 c{ci}(u64 pc);")); }
    out.push(format!("static u64 (*const rv_chunks[])(u64) = {{{}}};", (0..chunks.len()).map(|i| format!("c{i}")).collect::<Vec<_>>().join(",")));
    out.push("u64 rv_call(u64 pc, u64 ret, u64 sp) {".into());
    out.push("for (;;) { u64 o = pc - LO; unsigned c = (o < SPAN && !(o & 1)) ? rv_ctab[o >> 1] : 0;".into());
    out.push("  if (!c) trap(pc, \"no translated code at this address\");".into());
    out.push("  pc = rv_chunks[c - 1](pc); if (UNLIKELY(exiting)) return 0; if (pc == ret && R.x[2] == sp) return pc; } }".into());
    out.push("int rv_run(u64 sp) {".into());
    out.push("u64 pc = rv_entry; R.x[2] = sp;".into());
    out.push("for (;;) { u64 o = pc - LO; unsigned c = (o < SPAN && !(o & 1)) ? rv_ctab[o >> 1] : 0;".into());
    out.push("  if (!c) trap(pc, \"no translated code at this address\");".into());
    out.push("  pc = rv_chunks[c - 1](pc); if (UNLIKELY(exiting)) return (int)R.x[10]; } }".into());
    out[0] = format!("#include \"{prog_header}\"");
    let undecoded = code.values().filter(|c| c.0.is_none()).count();
    eprintln!("lifter: riscv64: {} chunks, {} leaf functions, {copies} copies; {} instructions ({undecoded} undecoded), {} dispatch targets, {} labels",
        chunks.len(), leaves.len(), code.len(), dl.len(), labels.len());
    Ok(Output { header: hdr.join("\n") + "\n", main: out.join("\n") + "\n", chunks: files })
}

/// Is this file a riscv64 ELF (so this front end's)?
/// For rv2c/difftest.py (`lifter --rv64-one <in>`): each input line `<hex address> <hex instruction>` (16 or
/// 32 bits) becomes one output line, `<name>\t<C>`: the C this front end writes for that one instruction
/// with no labels (a branch or jump is `{pc=<target>;goto dispatch;}`), or `UNSUP\t` when it does not decode.
pub fn one_lines(input: &str) -> String {
    let mut tr = Tr { ret_sites: HashMap::new(), local_jt: HashMap::new(), fr: Vec::new(), inline: 0, inline_sfx_out: String::new(), sfx: String::new(),
        inline_ret: None, code: BTreeMap::new(), leaves: HashMap::new(), ret_ovr: None, back: HashSet::new() };
    let mut out = String::new();
    for l in input.lines() {
        let mut f = l.split_whitespace();
        let (Some(a), Some(w)) = (f.next(), f.next()) else { continue };
        let (Ok(a), Ok(w)) = (u64::from_str_radix(a, 16), u32::from_str_radix(w, 16)) else { out += "UNSUP\t\n"; continue };
        let (d, sz) = if w & 3 == 3 { (dec32(w), 4) } else { (dec16(w & 0xffff), 2) };
        match d {
            Some(d) => { let mut b = String::new(); tr.emit(a, &d, sz, &|_| false, &mut b); out += &format!("{}\t{}\n", d.n, b); }
            None => out += "UNSUP\t\n",
        }
    }
    out
}

pub fn is_riscv64_elf(data: &[u8]) -> bool { data.len() >= 20 && &data[..4] == b"\x7fELF" && data[4] == 2 && u16_(data, 18) == 243 }

/// Lifts the riscv64 ELF `exe` to `out` (app.c): `app.c` (the memory image, the tables, the drivers), `app_rv64.h`
/// and `app_<n>.c` for the chunks, and `app.env` for tools/build-app.sh (the base: linux-rv64).
/// `LIFTER_RV2C_NAMES=1` names the files as rv2c.py did (prog.h, main.c, c<n>.c, including rv2c-rt.h), to compare.
pub fn lift(exe: &std::path::Path, out: &std::path::Path) -> Result<(), String> {
    let data = std::fs::read(exe).map_err(|e| format!("{}: {e}", exe.display()))?;
    let dir = out.parent().filter(|p| !p.as_os_str().is_empty()).unwrap_or(std::path::Path::new("."));
    let stem = out.file_stem().and_then(|s| s.to_str()).unwrap_or("app");
    let w = |p: std::path::PathBuf, s: &str| std::fs::write(&p, s).map_err(|e| format!("{}: {e}", p.display()));
    if std::env::var("LIFTER_RV2C_NAMES").ok().as_deref() == Some("1") {
        let o = translate(&data, "rv2c-rt.h", "prog.h")?;
        std::fs::create_dir_all(out).map_err(|e| e.to_string())?;
        w(out.join("prog.h"), &o.header)?; w(out.join("main.c"), &o.main)?;
        for (i, c) in o.chunks.iter().enumerate() { w(out.join(format!("c{i}.c")), c)?; }
        return Ok(());
    }
    let h = format!("{stem}_rv64.h");
    let o = translate(&data, "linux-rv64/rv64.h", &h)?;
    w(dir.join(&h), &o.header)?;
    w(out.to_path_buf(), &o.main)?;
    // (old chunk files of an earlier lift must not be linked)
    if let Ok(rd) = std::fs::read_dir(dir) {
        for f in rd.flatten() {
            let n = f.file_name().to_string_lossy().into_owned();
            if n.starts_with(&format!("{stem}_")) && (n.ends_with(".c") || n.ends_with(".c.o")) { let _ = std::fs::remove_file(f.path()); }
        }
    }
    for (i, c) in o.chunks.iter().enumerate() { w(dir.join(format!("{stem}_{i}.c")), c)?; }
    w(dir.join("app.env"), "GUEST_BITS=64\nOS=linuxrv64\n")?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn decodes() {
        let i = dec32(0x00150513).unwrap(); // addi a0, a0, 1
        assert_eq!((i.n.as_str(), i.rd, i.rs1, i.imm), ("addi", 10, 10, 1));
        let i = dec16(0x4515).unwrap(); // c.li a0, 5
        assert_eq!((i.n.as_str(), i.rd, i.rs1, i.imm), ("addi", 10, 0, 5));
        let i = dec32(0xfe0718e3).unwrap(); // bnez a4, -16
        assert_eq!((i.n.as_str(), i.rs1, i.rs2, i.imm), ("bne", 14, 0, -16));
        assert_eq!(regs_named("x1=x10+0x1f2; f3=FS(f31);L1f0:", b'x', true), vec![1, 10]);
        assert_eq!(regs_named("x1=x10+0x1f2; f3=FS(f31);L1f0:", b'f', false), vec![3, 31]);
    }
}
