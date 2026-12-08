// SPDX-License-Identifier: GPL-2.0-or-later
//! The lifter's back end: passes over the C a front end emitted for one function, which do not depend on the
//! guest's instruction set (tools/multiisa/FRONTENDS.md). A body is C text with `L_<hex>:;` labels at the start of
//! a line, `goto L_<hex>;` jumps, `return;` returns, and registers in `c->r` (`R`); its head declares the function
//! and ends with `PROF_FN(...);`. The x86 front end (main.rs) is the only one today.
use std::collections::BTreeSet;
use std::fmt::Write as _;

/// LIFTER_LOCAL_REGS: 0 off (default), 1 functions with a loop, 2 (`all`) every plain function. A function without
/// a loop gains nothing (clang already drops the stores a later one overwrites) and pays the copies at each call.
pub(crate) fn local_regs() -> u8 {
    static ON: std::sync::OnceLock<u8> = std::sync::OnceLock::new();
    *ON.get_or_init(|| match std::env::var("LIFTER_LOCAL_REGS").as_deref() { Ok("1") => 1, Ok("all") => 2, _ => 0 })
}

/// Whether a lifted body jumps back to a label of its own (a loop), in its emitted C.
pub(crate) fn has_loop(s: &str, head_len: usize) -> bool {
    let body = &s[head_len..];
    let mut seen = std::collections::HashSet::new();
    let mut i = 0;
    while i < body.len() {
        let rest = &body[i..];
        if rest.starts_with("L_") && (i == 0 || body.as_bytes()[i - 1] == b'\n') {
            if let Some(e) = rest.find(":;") { seen.insert(&rest[..e]); }
        } else if let Some(t) = rest.strip_prefix("goto L_") {
            let e = t.find(';').unwrap_or(t.len());
            if seen.contains(&rest[5..5 + 2 + e]) { return true; }
        }
        i += rest.chars().next().map_or(1, |c| c.len_utf8());
    }
    false
}

/// The calls in a body's C from `from` to `to` that cost a loop with its registers in `rl` its copies: the statements
/// that pass `c` to a call (as local_regs_fn finds them: `name(c,` `name(c)` `name(&c`, not __builtin_expect) of the
/// runtime, a helper of rt/cpu.h, an indirect call, or a lifted function that reaches a recursion (FN_RECURSES). A
/// call of another lifted function does not count: clang inlines it, or it is a call the loop would make anyway.
fn calls_in(s: &str, from: usize, to: usize) -> usize {
    let b = s.as_bytes();
    let ident = |ch: u8| ch.is_ascii_alphanumeric() || ch == b'_';
    let rec = FN_RECURSES.get();
    let mut n = 0;
    for i in from.max(1)..to.min(b.len().saturating_sub(3)) {
        if b[i] == b'(' && ident(b[i - 1]) && (b[i + 1..].starts_with(b"c,") || b[i + 1..].starts_with(b"c)") || (b[i + 1..].starts_with(b"&c") && !ident(b[i + 3]))) {
            let mut n0 = i; while n0 > 0 && ident(b[n0 - 1]) { n0 -= 1; }
            let name = &s[n0..i];
            let lifted = name.strip_prefix("f_").and_then(|h| u64::from_str_radix(h, 16).ok());
            let noret = lifted.is_some_and(|a| FN_NORET.get().is_some_and(|m| m.contains(&a)));
            if name != "__builtin_expect" && !noret && lifted.is_none_or(|a| !lr_rec_free() && rec.is_some_and(|r| r.contains(&a))) { n += 1; }
        }
    }
    n
}

/// LIFTER_LR_REC=0: a call of a lifted function that reaches a recursion counts as cheap too (with LIFTER_REGARGS it
/// passes the registers as arguments)
fn lr_rec_free() -> bool { std::env::var("LIFTER_LR_REC").is_ok_and(|v| v == "0") }

/// A Linux app's functions that never return (main.rs noreturn_body): a call of one costs a loop no copies, its path
/// ends there (set after the bodies are first emitted; the bodies with loops that call one are emitted again)
pub(crate) static FN_NORET: std::sync::OnceLock<BTreeSet<u64>> = std::sync::OnceLock::new();

/// The lifted functions whose direct calls reach a recursion (set once the functions are found).
pub(crate) static FN_RECURSES: std::sync::OnceLock<BTreeSet<u64>> = std::sync::OnceLock::new();

/// LIFTER_LR_CALL_BYTES=<n> (with LIFTER_LOCAL_REGS=1): the registers in `rl` only for a function with loops, each of
/// which has at least n bytes of C (from its label to the jump back) per call that counts (calls_in), or none. `rl`
/// costs a copy of all 16 registers each way at each call: in a loop of calls of the runtime, a helper, a function
/// pointer (printf_core's, qsort's) or a recursion (binary-trees' main) that costs more than it saves. 4000 (the
/// multiisa build): CoreMark +17% and Doom -2% against every function with a loop, and the mb set
/// (explore: fannkuch, nbody, sha256, binary-trees, qsort, snprintf) back to the default build's times, where every
/// function with a loop had it up to 23% slower (snprintf).
pub(crate) fn lr_call_bytes() -> Option<usize> {
    static N: std::sync::OnceLock<Option<usize>> = std::sync::OnceLock::new();
    *N.get_or_init(|| std::env::var("LIFTER_LR_CALL_BYTES").ok().and_then(|v| v.parse().ok()))
}

/// Whether each loop of a body (has_loop's jumps back; a loop is taken as the text from its label to the jump back,
/// the blocks being in address order) has at least `per` bytes of C per call that counts, and it has one.
pub(crate) fn has_sparse_loop(s: &str, head_len: usize, per: usize) -> bool {
    let body = &s[head_len..];
    let mut seen = std::collections::HashMap::new();
    let (mut i, mut any) = (0, false);
    while i < body.len() {
        let rest = &body[i..];
        if rest.starts_with("L_") && (i == 0 || body.as_bytes()[i - 1] == b'\n') {
            if let Some(e) = rest.find(":;") { seen.insert(&rest[..e], i); }
        } else if let Some(t) = rest.strip_prefix("goto L_") {
            let e = t.find(';').unwrap_or(t.len());
            if let Some(&at) = seen.get(&rest[5..5 + 2 + e]) {
                let n = calls_in(body, at, i);
                if n != 0 && (i - at) / n < per { return false; }
                any = true;
            }
        }
        i += rest.chars().next().map_or(1, |c| c.len_utf8());
    }
    any
}

/// One plain function with its registers in `rl` (LIFTER_LOCAL_REGS): `rl` filled from c->r on entry; c->r written
/// before each statement that passes `c` to a call (a lifted function, the runtime, a helper of rt/cpu.h) and read
/// back after it; c->r written before each return. Statements are the emitted ones: they end at `;` and start after
/// `;`, `{`, `}` or a line's start.
pub(crate) fn local_regs_fn(s: &str, head_len: usize, entry: u64) -> String {
    const OUT: &str = "__builtin_memcpy(c->r,rl,sizeof rl);";
    const IN: &str = "__builtin_memcpy(rl,c->r,sizeof rl);";
    // LIFTER_REGSETS: a direct call of a lifted function writes only the registers it may read and reads back only
    // those it may write; a return writes only those this function may write (the others are as they were in c->r)
    let sets = REGSETS.get();
    let copy = |m: u16, out: bool| -> String {
        if m == 0xFFFF { return (if out { OUT } else { IN }).to_string(); }
        (0..16).filter(|n| m >> n & 1 != 0).map(|n| if out { format!("c->r[{n}]=rl[{n}];") } else { format!("rl[{n}]=c->r[{n}];") }).collect()
    };
    let lo = LIVEOUT.get().and_then(|m| m.get(&entry)).copied().unwrap_or(0xFFFF);
    let ret_out = copy(sets.and_then(|m| m.get(&entry)).map_or(0xFFFF, |&(_, w)| w) & lo, true);
    // (LIFTER_LIVEOUT: between two LO_MARKs, which main.rs takes out once it placed the bodies in files as if each
    // return wrote all sixteen: the files' clusters as they were)
    let ret_out = if LIVEOUT.get().is_some() && lo != 0xFFFF { format!("{LO_MARK}{ret_out}{LO_MARK}") } else { ret_out };
    let b = s.as_bytes();
    let ident = |ch: u8| ch.is_ascii_alphanumeric() || ch == b'_';
    let mut ins: Vec<(usize, String)> = Vec::new();
    let mut i = head_len;
    while i + 3 < b.len() {
        // `name(c,` `name(c)` `name(&c`
        if b[i] == b'(' && i > head_len && ident(b[i - 1]) && (b[i + 1..].starts_with(b"c,") || b[i + 1..].starts_with(b"c)") || (b[i + 1..].starts_with(b"&c") && !ident(b[i + 3]))) {
            let mut n0 = i; while n0 > 0 && ident(b[n0 - 1]) { n0 -= 1; }
            let name = &s[n0..i];
            if name != "__builtin_expect" {
                let mut j = n0; while j > head_len && !matches!(b[j - 1], b';' | b'{' | b'}' | b'\n') { j -= 1; }
                let (mut k, mut depth) = (i, 0i32);
                while k < b.len() { if b[k] == b'(' { depth += 1; } else if b[k] == b')' { depth -= 1; if depth == 0 { break; } } k += 1; }
                let callee = if b[i + 1..].starts_with(b"c)") { name.strip_prefix("f_").and_then(|h| u64::from_str_radix(h, 16).ok()).and_then(|a| sets.and_then(|m| m.get(&a))) } else { None };
                let (o, n) = match callee { Some(&(r, w)) => (copy(r, true), copy(w, false)), None => (OUT.to_string(), IN.to_string()) };
                if let Some(e) = s[k..].find(';') { ins.push((j, o)); ins.push((k + e + 1, n)); }
            }
        }
        if b[i..].starts_with(b"return") && !ident(b[i - 1]) && !ident(b[i + 6]) { ins.push((i, ret_out.clone())); }
        i += 1;
    }
    ins.sort_by_key(|x| x.0);
    let p = s[..head_len].find("PROF_FN(").and_then(|k| s[k..].find(';').map(|e| k + e + 1)).expect("PROF_FN's end");
    let mut out = String::with_capacity(s.len() + ins.len() * 40 + 64);
    out.push_str("#undef R\n#define R rl\n");
    out.push_str(&s[..p]); out.push_str("u64 rl[16];"); out.push_str(IN); out.push_str(&s[p..head_len]);
    let mut last = head_len;
    for (at, t) in ins { out.push_str(&s[last..at]); out.push_str(&t); last = at; }
    out.push_str(&s[last..]);
    out
}

/// LIFTER_LIVEOUT=1: the registers each function's callers may read after it returns (main.rs liveout)
pub(crate) const LO_MARK: char = '\u{3}';
pub(crate) static LIVEOUT: std::sync::OnceLock<std::collections::HashMap<u64, u16>> = std::sync::OnceLock::new();
/// LIFTER_REGSETS=1: each lifted function's registers read and written (main.rs regsets)
pub(crate) static REGSETS: std::sync::OnceLock<std::collections::HashMap<u64, (u16, u16)>> = std::sync::OnceLock::new();
pub(crate) fn regsets_on() -> bool { std::env::var("LIFTER_REGSETS").map(|v| v == "1").unwrap_or(false) }

/// The most bytes of C one lifted body is written as (LIFTER_PART_BYTES; 0: no limit). clang's time on one function
/// grows faster than its size (CodeGenPrepare, WebAssembly's register stackify and coloring): Narbacular Drop's
/// largest body, 1.8 MB of C, took 150 s at -O1, three quarters of its build (docs/research/builder-in-the-page.md).
pub(crate) fn part_bytes() -> usize {
    static N: std::sync::OnceLock<usize> = std::sync::OnceLock::new();
    *N.get_or_init(|| match std::env::var("LIFTER_PART_BYTES").ok().and_then(|v| v.parse::<usize>().ok()) { Some(0) => usize::MAX, Some(n) => n, None => PART_BYTES })
}
const PART_BYTES: usize = 131072;
/// Marks where the C of one function may go to another file than the one before it (main's --split): a body's parts.
pub(crate) const PIECE: char = '\u{1}';

/// A body over part_bytes() as parts: each a function of its own, `u64 p_<entry>_<k>(c, at, &flags)`, entered at one of
/// its labels (`at`), returning the label of another part to go on at, or 0 when the guest function returns. The
/// function itself (`f_<entry>`, or `b_<entry>` when soft entries share the body) runs the parts in turn, so a loop
/// that crosses parts does not grow the stack. The parts are cut at labels, in address order, so the part that holds
/// a label is known by the label's address. The flags go from part to part through `fp_`; the registers are in `c`
/// already. Only for bodies whose one local is the flags (no landing pads, not a Linux app's, a DOS program's or a
/// machine's), and whose returns are plain `return;` (no LIFTER_MUSTTAIL). Each part may go to a file of its own (PIECE).
pub(crate) fn split_body(entry: u64, head: &str, body: &str, plain: bool) -> String {
    // the body's lines, cut before a label once a part has its size
    let label_of = |l: &str| -> Option<u64> { l.strip_prefix("L_").and_then(|r| r.strip_suffix(":;")).and_then(|h| u64::from_str_radix(h, 16).ok()) };
    let mut parts: Vec<(u64, String)> = Vec::new();   // (its first label, its C)
    let (mut cur, mut start) = (String::new(), None::<u64>);
    for line in body.lines() {
        if let Some(l) = label_of(line) {
            if start.is_none() { start = Some(l); }
            else if cur.len() >= part_bytes() {
                writeln!(cur, "goto L_{l:x};").unwrap();   // what runs on into the next part
                parts.push((start.unwrap(), std::mem::take(&mut cur)));
                start = Some(l);
            }
        }
        cur.push_str(line); cur.push('\n');
    }
    parts.push((start.unwrap_or(entry), cur));
    // the labels each part holds; a goto to another part's label becomes a return to the loop, with the flags
    let owns: Vec<BTreeSet<u64>> = parts.iter().map(|(_, c)| c.lines().filter_map(label_of).collect()).collect();
    let part_of = |a: u64| owns.iter().position(|o| o.contains(&a));
    let mut enter: Vec<BTreeSet<u64>> = vec![BTreeSet::new(); parts.len()];   // where each part is entered
    if let Some(k) = part_of(entry) { enter[k].insert(entry); }
    for a in head.match_indices("case 0x").filter_map(|(i, _)| head[i + 7..].split(|c: char| !c.is_ascii_hexdigit()).next()).filter_map(|h| u64::from_str_radix(h, 16).ok()) {
        if let Some(k) = part_of(a) { enter[k].insert(a); }
    }
    let mut texts = Vec::new();
    for (k, (_, c)) in parts.iter().enumerate() {
        let mut out = String::with_capacity(c.len() + 1024); let mut rest = c.as_str();
        while let Some(i) = rest.find("goto L_") {
            let hex: String = rest[i + 7..].chars().take_while(|ch| ch.is_ascii_hexdigit()).collect();
            let t = u64::from_str_radix(&hex, 16).expect("a label");
            out.push_str(&rest[..i]);
            let after = &rest[i + 7 + hex.len()..];
            if owns[k].contains(&t) || !after.starts_with(';') { out.push_str(&rest[i..i + 7 + hex.len()]); }
            else {
                let j = part_of(t).expect("a goto to a label of the body");
                enter[j].insert(t);
                write!(out, "{{*fp_=f;return 0x{t:x}ull;}}").unwrap();
                rest = &after[1..]; continue;
            }
            rest = after;
        }
        out.push_str(rest);
        texts.push(out.replace("return;", "return 0;"));
    }
    // the function: its declarations, its soft entries (from the head), and the loop over the parts
    let mut s = String::new();
    for k in 0..parts.len() { writeln!(s, "u64 p_{entry:x}_{k}(Cpu*__restrict c,u64 at,Flags*fp_);").unwrap(); }
    let (sig, first) = if plain { (format!("void f_{entry:x}(Cpu*__restrict c)"), format!("0x{entry:x}ull")) }
        else {
            let def = format!("static void b_{entry:x}(Cpu*__restrict c,u64 at){{");
            s.push_str(&head[..head.find(&def).expect("the shared body's definition")]);
            (format!("static void b_{entry:x}(Cpu*__restrict c,u64 at)"), format!("at?at:0x{entry:x}ull"))
        };
    let init = if head.contains("Flags f=c->jf;") { "c->jf" } else { "{0}" };   // (flags_in)
    write!(s, "{sig}{{Flags f={init};u64 a={first};do{{").unwrap();
    for (k, (st, _)) in parts.iter().enumerate() {
        if k + 1 < parts.len() { write!(s, "if(a<0x{:x}ull)a=p_{entry:x}_{k}(c,a,&f);else ", parts[k + 1].0).unwrap(); }
        else { write!(s, "a=p_{entry:x}_{k}(c,a,&f);").unwrap(); }
        let _ = st;
    }
    s.push_str("}while(a);}\n");
    for (k, t) in texts.iter().enumerate() {
        s.push(PIECE);
        write!(s, "u64 p_{entry:x}_{k}(Cpu*__restrict c,u64 at,Flags*fp_){{Flags f=*fp_;(void)f;switch(at){{").unwrap();
        for a in &enter[k] { write!(s, "case 0x{a:x}ull:goto L_{a:x};").unwrap(); }
        writeln!(s, "}}rt_trap(at);return 0;").unwrap();
        s.push_str(t);
        s.push_str("return 0;}\n");
    }
    s
}

/// A machine's image: each store of an instruction's C (`M64(a)=(v);`, reads and writes being one macro in a
/// program) as a call (`MW64(a,(v));`), so that the MMU knows a write and a device's register sees it.
pub(crate) fn machine_stores(s: &str) -> String {
    const NAMES: [&str; 7] = ["MF32", "MF64", "M8", "M16", "M32", "M64", "MV"];
    let b = s.as_bytes();
    let close = |from: usize| -> usize { // the index of the ')' closing the '(' before `from`
        let mut depth = 1; let mut k = from;
        while k < b.len() { match b[k] { b'(' => depth += 1, b')' => { depth -= 1; if depth == 0 { return k; } } _ => {} } k += 1; }
        panic!("unbalanced parentheses in {s}");
    };
    let mut out = String::new(); let mut k = 0;
    while k < b.len() {
        let at = NAMES.iter().find(|n| s[k..].starts_with(&format!("{n}(")) && (k == 0 || !(b[k - 1].is_ascii_alphanumeric() || b[k - 1] == b'_')));
        let Some(name) = at else { out.push(b[k] as char); k += 1; continue };
        let open = k + name.len() + 1; let end = close(open);
        let inner = machine_stores(&s[open..end]);
        if b.get(end + 1) == Some(&b'=') && b.get(end + 2) != Some(&b'=') {
            // the value: up to the `;` (or the end of the enclosing group) at this depth
            let mut depth = 0i32; let mut e = end + 2;
            while e < b.len() { match b[e] { b'(' | b'{' | b'[' => depth += 1, b')' | b'}' | b']' => { if depth == 0 { break; } depth -= 1; } b';' if depth == 0 => break, _ => {} } e += 1; }
            out.push_str(&format!("MW{}({inner},({}))", &name[1..], machine_stores(&s[end + 2..e])));
            k = e;
        } else {
            out.push_str(&format!("{name}({inner})"));
            k = end + 1;
        }
    }
    out
}

