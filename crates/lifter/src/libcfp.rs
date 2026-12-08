// SPDX-License-Identifier: GPL-2.0-or-later
//! The C library's hot helpers (memcpy, memmove, memset, strlen, memcmp, ...) known by their bytes in a stripped static
//! ELF, for LIFTER_HLE=1 (they run as the host's). The references (libcfp_refs.rs, tools/libc-fingerprints.py) are
//! whole functions of known builds. A candidate matches one when it is the same function at another address:
//! - its instructions are the same, of the same lengths, byte for byte, except for what the address moves: a branch
//!   out of the function (its rel8/rel32) and a RIP-relative displacement; a branch inside goes to the same offset;
//! - each branch out goes to a function matched as the one the reference's goes to (musl's memmove → memcpy);
//! - it is a whole function: it begins where a function may (a symbol or an unwind entry's start, an address aligned
//!   to 16, or right after a ret or padding), its last instruction leaves it, no known function begins inside it, and
//!   an unwind entry (.eh_frame FDE) at its start spans it (with padding only after it);
//! - no reference of another function matches at the same address.
//! A wrong match would make the app run another function than its own: what is not certain is no match.
use iced_x86::{Decoder, DecoderOptions, FlowControl, OpKind};
use std::collections::{BTreeMap, BTreeSet};

pub struct Ref {
    pub name: &'static str,
    pub origin: &'static str,
    /// where the reference was in its build: its branches out are by their targets there
    pub va: u64,
    /// its branches out: (target in its build, the name of the function there)
    pub ext: &'static [(u64, &'static str)],
    pub bytes: &'static [u8],
}

#[path = "libcfp_refs.rs"]
mod refs;
pub use refs::REFS;

/// A function's bytes as its address leaves them: masked (0) where the address shows, which bytes are compared, where
/// its instructions begin, its branches out (offset of the instruction, target) and whether it reads RIP-relative.
#[derive(PartialEq, Eq, Debug)]
pub struct Shape {
    pub masked: Vec<u8>,
    pub cmp: Vec<bool>,
    pub starts: Vec<usize>,
    pub ext: Vec<(usize, u64)>,
    pub riprel: bool,
}

/// `bytes` (a whole function, at `va`) as a Shape; None when it does not decode as one (an invalid instruction, one
/// that reaches past the end, an inner branch into an instruction, a last instruction that does not leave)
pub fn shape(bytes: &[u8], va: u64) -> Option<Shape> {
    let n = bytes.len();
    let mut d = Decoder::with_ip(64, bytes, va, DecoderOptions::NONE);
    let (mut masked, mut cmp, mut starts, mut ext, mut riprel) = (bytes.to_vec(), vec![true; n], Vec::new(), Vec::new(), false);
    let mut inner = Vec::new();
    let mut last = None;
    while d.can_decode() {
        let at = d.position();
        let i = d.decode();
        if i.is_invalid() || at + i.len() > n { return None; }
        starts.push(at);
        let co = d.get_constant_offsets(&i);
        let mut mask = |o: usize, s: usize| for k in at + o..at + o + s { masked[k] = 0; cmp[k] = false; };
        if (0..i.op_count()).any(|k| matches!(i.op_kind(k), OpKind::NearBranch16 | OpKind::NearBranch32 | OpKind::NearBranch64)) {
            let t = i.near_branch_target();
            if t >= va && t < va + n as u64 { inner.push((t - va) as usize); }
            else {
                // the branch's displacement is the last 1 or 4 bytes of the instruction
                let s = if co.has_immediate() { co.immediate_size() } else if co.has_displacement() { co.displacement_size() } else { if i.len() <= 3 { 1 } else { 4 } };
                mask(i.len() - s, s);
                ext.push((at, t));
            }
        }
        if i.is_ip_rel_memory_operand() {
            if !co.has_displacement() { return None; }
            mask(co.displacement_offset(), co.displacement_size());
            riprel = true;
        }
        last = Some(i.flow_control());
    }
    if !matches!(last, Some(FlowControl::Return | FlowControl::UnconditionalBranch | FlowControl::IndirectBranch | FlowControl::Interrupt)) { return None; }
    if inner.iter().any(|t| starts.binary_search(t).is_err()) { return None; }
    Some(Shape { masked, cmp, starts, ext, riprel })
}

/// One function found: its address, its length, the reference's name and build
pub struct Found { pub va: u64, pub len: u64, pub name: &'static str, pub origin: &'static str }

/// The references found in an image: `sections` (va, bytes), `is_code`, the known function starts `seeds` (symbols and
/// unwind entries) and the unwind entries' ranges `fdes` (start → length). `want`: which names to look for.
pub fn find(sections: &[(u64, &[u8])], is_code: &dyn Fn(u64) -> bool, seeds: &[u64], fdes: &BTreeMap<u64, u64>, want: &dyn Fn(&str) -> bool) -> Vec<Found> {
    let refs: Vec<(&Ref, Shape)> = REFS.iter().filter(|r| want(r.name)).filter_map(|r| {
        let s = shape(r.bytes, r.va)?;
        // each branch out names its function
        if s.ext.iter().any(|(_, t)| !r.ext.iter().any(|(x, _)| x == t)) { return None; }
        Some((r, s))
    }).collect();
    // by their first byte (never masked: no function begins with the displacement of a branch)
    let mut by_first: BTreeMap<u8, Vec<usize>> = BTreeMap::new();
    for (k, (r, s)) in refs.iter().enumerate() { if s.cmp[0] { by_first.entry(r.bytes[0]).or_default().push(k); } }
    let seedset: BTreeSet<u64> = seeds.iter().copied().collect();
    // candidates: (address, reference, targets of its branches out)
    let mut cands: Vec<(u64, usize, Vec<u64>)> = Vec::new();
    for &(sva, bytes) in sections {
        for off in 0..bytes.len() {
            let Some(ks) = by_first.get(&bytes[off]) else { continue };
            let a = sva + off as u64;
            if !is_code(a) { continue; }
            let begins = seedset.contains(&a) || a % 16 == 0 || (off > 0 && matches!(bytes[off - 1], 0xC3 | 0xCC | 0x90));
            if !begins { continue; }
            // inside a function its unwind entry says is another's
            if fdes.range(..a).next_back().is_some_and(|(&s, &l)| a < s + l) { continue; }
            for &k in ks {
                let (r, s) = &refs[k];
                let n = r.bytes.len();
                if off + n > bytes.len() { continue; }
                let b = &bytes[off..off + n];
                if (0..n).any(|p| s.cmp[p] && b[p] != r.bytes[p]) { continue; }
                // a known function begins inside it
                if seedset.range(a + 1..a + n as u64).next().is_some() { continue; }
                // its unwind entry spans it, and only padding follows it there
                if let Some(&l) = fdes.get(&a) {
                    if l < n as u64 || off + l as usize > bytes.len() || bytes[off + n..off + l as usize].iter().any(|&x| x != 0xCC && x != 0x90) { continue; }
                }
                let Some(c) = shape(b, a) else { continue };
                if c.cmp != s.cmp || c.starts != s.starts || c.ext.iter().map(|e| e.0).ne(s.ext.iter().map(|e| e.0)) || c.masked != s.masked { continue; }
                cands.push((a, k, c.ext.iter().map(|e| e.1).collect()));
            }
        }
    }
    // one name an address, or none
    let mut names: BTreeMap<u64, BTreeSet<&str>> = BTreeMap::new();
    for (a, k, _) in &cands { names.entry(*a).or_default().insert(refs[*k].0.name); }
    cands.retain(|(a, _, _)| names[a].len() == 1);
    // each branch out goes to a function matched as the reference's goes to (until nothing more drops out)
    loop {
        let at: BTreeMap<u64, &str> = cands.iter().map(|(a, k, _)| (*a, refs[*k].0.name)).collect();
        let before = cands.len();
        cands.retain(|(_, k, ts)| {
            let (r, s) = &refs[*k];
            ts.iter().zip(&s.ext).all(|(t, (_, rt))| r.ext.iter().find(|(x, _)| x == rt).is_some_and(|(_, want)| at.get(t) == Some(want)))
        });
        if cands.len() == before { break; }
    }
    let mut out: Vec<Found> = Vec::new();
    for (a, k, _) in cands {
        if out.iter().any(|f| f.va == a) { continue; }
        out.push(Found { va: a, len: refs[k].0.bytes.len() as u64, name: refs[k].0.name, origin: refs[k].0.origin });
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn refs_decode() {
        for r in REFS {
            let s = shape(r.bytes, r.va).unwrap_or_else(|| panic!("{} of {} does not decode as a function", r.name, r.origin));
            for (_, t) in &s.ext { assert!(r.ext.iter().any(|(x, _)| x == t), "{} of {}: a branch out to {t:#x} not named", r.name, r.origin); }
            assert!(!s.riprel, "{} of {} reads RIP-relative", r.name, r.origin);
        }
    }
    #[test]
    fn moved() {
        // each reference found at another address, and in a section of padding with it twice (musl's memmove and memcpy together)
        let (mm, mc) = (REFS.iter().find(|r| r.origin.starts_with("musl") && r.name == "memmove").unwrap(), REFS.iter().find(|r| r.origin.starts_with("musl") && r.name == "memcpy").unwrap());
        let mut text = vec![0xCCu8; 0x40];
        let mc_at = 0x40u64;
        text.extend_from_slice(mc.bytes);
        while text.len() % 16 != 0 { text.push(0xCC); }
        let mm_at = text.len() as u64;
        let mut b = mm.bytes.to_vec();
        // its jae to memcpy (0f 83 rel32 at offset 9), moved
        let rel = (0x1000 + mc_at) as i64 - (0x1000 + mm_at + 9 + 6) as i64;
        b[11..15].copy_from_slice(&(rel as i32).to_le_bytes());
        text.extend_from_slice(&b);
        text.extend_from_slice(&[0xCC; 16]);
        let base = 0x1000u64;
        let f = find(&[(base, &text)], &|_| true, &[], &BTreeMap::new(), &|_| true);
        let mut got: Vec<(u64, &str)> = f.iter().map(|f| (f.va - base, f.name)).collect();
        got.sort();
        assert_eq!(got, vec![(mc_at, "memcpy"), (mm_at, "memmove")]);
        // its memcpy gone: memmove goes to no memcpy, so it is not known either
        text[mc_at as usize] = 0xCC;
        let f = find(&[(base, &text)], &|_| true, &[], &BTreeMap::new(), &|_| true);
        assert!(f.is_empty(), "{:?}", f.iter().map(|f| f.name).collect::<Vec<_>>());
    }
    #[test]
    fn not_whole() {
        // the zig strlen with a byte changed, or inside another function's unwind entry: not found
        let r = REFS.iter().find(|r| r.name == "strlen").unwrap();
        let mut text = vec![0xCCu8; 16];
        text.extend_from_slice(r.bytes);
        text.extend_from_slice(&[0xCC; 16]);
        assert_eq!(find(&[(0x1000, &text)], &|_| true, &[], &BTreeMap::new(), &|_| true).len(), 1);
        let fdes: BTreeMap<u64, u64> = [(0x1008u64, 0x40u64)].into_iter().collect();
        assert_eq!(find(&[(0x1000, &text)], &|_| true, &[], &fdes, &|_| true).len(), 0);
        text[16 + 5] ^= 1;
        assert_eq!(find(&[(0x1000, &text)], &|_| true, &[], &BTreeMap::new(), &|_| true).len(), 0);
    }
}
