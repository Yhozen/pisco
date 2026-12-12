// SPDX-License-Identifier: GPL-2.0-or-later
//! SPIR-V modules (Vulkan's shaders) found inside any file, as web/gpu/spirv.js finds them for tools/shader-prep.mjs:
//! the magic, a header check (version 1.0 to 1.6, bound below 2^22, schema 0, an OpCapability first), then a walk of
//! the instructions. SPIR-V says no size: a module ends after its last OpFunctionEnd (and the non-semantic OpExtInst
//! that may follow it); the walk stops at a word count of 0, past the bytes, or at the next module's magic.

pub const MAGIC: u32 = 0x0723_0203;

/// A module at `at`: where it ends, and its entry points' execution models (OpEntryPoint's first operand).
pub struct Module {
    pub end: usize,
    pub models: Vec<u32>,
}

fn word(d: &[u8], o: usize) -> u32 {
    u32::from_le_bytes([d[o], d[o + 1], d[o + 2], d[o + 3]])
}

pub fn module_at(d: &[u8], at: usize) -> Option<Module> {
    if at + 24 > d.len() || word(d, at) != MAGIC {
        return None;
    }
    let version = word(d, at + 4);
    if !(0x10000..=0x10600).contains(&version) || version & 0xFF00_00FF != 0 || word(d, at + 12) >= 1 << 22 || word(d, at + 16) != 0 {
        return None;
    }
    if word(d, at + 20) & 0xFFFF != 17 {
        return None;
    }
    let (mut o, mut end, mut models) = (at + 20, 0usize, Vec::new());
    while o + 4 <= d.len() {
        let w = word(d, o);
        let (n, op) = ((w >> 16) as usize, w & 0xFFFF);
        if n == 0 || w == MAGIC || o + 4 * n > d.len() {
            break;
        }
        if op == 15 && n >= 4 {
            models.push(word(d, o + 4));
        }
        if op == 56 {
            end = o + 4;
        } else if op == 12 && end > 0 && o == end {
            end = o + 4 * n;
        }
        o += 4 * n;
    }
    (end > 0 && !models.is_empty()).then_some(Module { end, models })
}

/// Every module in `d`: (offset, module), at any byte (a pack need not align them).
pub fn find(d: &[u8]) -> Vec<(usize, Module)> {
    let mut out = Vec::new();
    let mut at = 0;
    while at + 24 <= d.len() {
        if d[at] == 0x03 && word(d, at) == MAGIC {
            if let Some(m) = module_at(d, at) {
                let end = m.end;
                out.push((at, m));
                at = end;
                continue;
            }
        }
        at += 1;
    }
    out
}

/// An execution model's name, as web/gpu/spirv.js's MODELS says it.
pub fn model_name(m: u32) -> &'static str {
    match m {
        0 => "vertex",
        1 => "tess-control",
        2 => "tess-evaluation",
        3 => "geometry",
        4 => "fragment",
        5 => "compute",
        6 => "kernel",
        5267 | 5364 => "task",
        5268 | 5365 => "mesh",
        5313..=5318 => "ray",
        _ => "other",
    }
}

#[cfg(test)]
pub mod tests {
    use super::*;
    /// A small module: OpCapability Shader, OpMemoryModel, OpEntryPoint <model> %1 "main", OpExecutionMode (compute
    /// only), then void, a function type and a function that returns.
    pub fn module(model: u32) -> Vec<u8> {
        let main = u32::from_le_bytes(*b"main");
        let mut w: Vec<u32> = vec![MAGIC, 0x0001_0000, 0, 5, 0];
        w.extend([2 << 16 | 17, 1]); // OpCapability Shader
        w.extend([3 << 16 | 14, 0, 1]); // OpMemoryModel Logical GLSL450
        w.extend([5 << 16 | 15, model, 1, main, 0]); // OpEntryPoint model %1 "main"
        if model == 5 {
            w.extend([6 << 16 | 16, 1, 17, 1, 1, 1]); // OpExecutionMode %1 LocalSize 1 1 1
        }
        w.extend([2 << 16 | 19, 2]); // %2 = OpTypeVoid
        w.extend([3 << 16 | 33, 3, 2]); // %3 = OpTypeFunction %2
        w.extend([5 << 16 | 54, 2, 1, 0, 3]); // %1 = OpFunction %2 None %3
        w.extend([2 << 16 | 248, 4]); // OpLabel %4
        w.extend([1 << 16 | 253]); // OpReturn
        w.extend([1 << 16 | 56]); // OpFunctionEnd
        w.iter().flat_map(|x| x.to_le_bytes()).collect()
    }
    #[test]
    fn finds_modules_and_their_ends() {
        let (v, c) = (module(0), module(5));
        let mut d = vec![0x55u8; 7];
        d.extend(&v);
        d.extend([0u8; 13]);
        d.extend(&c);
        d.extend(&v[..40]); // a module cut short: no OpFunctionEnd, not counted
        let found = find(&d);
        assert_eq!(found.len(), 2);
        assert_eq!((found[0].0, found[0].1.end - found[0].0), (7, v.len()));
        assert_eq!((found[1].0, found[1].1.end - found[1].0), (7 + v.len() + 13, c.len()));
        assert_eq!((model_name(found[0].1.models[0]), model_name(found[1].1.models[0])), ("vertex", "compute"));
    }
    #[test]
    fn a_module_followed_by_another_ends_at_its_own_end() {
        let (v, f) = (module(0), module(4));
        let mut d = v.clone();
        d.extend(&f);
        let found = find(&d);
        assert_eq!(found.iter().map(|(at, m)| (*at, m.end)).collect::<Vec<_>>(), vec![(0, v.len()), (v.len(), v.len() + f.len())]);
    }
}
