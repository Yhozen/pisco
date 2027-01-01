// SPDX-License-Identifier: GPL-2.0-or-later
//! naga's part of a Direct3D 12 shader's way to WGSL, the same for the native host (translate.rs) and for the page
//! (crates/naga-wasm): what one translates so does the other.
use naga::{back, front, valid};

fn checked(m: &naga::Module, caps: valid::Capabilities) -> Result<valid::ModuleInfo, Box<naga::WithSpan<valid::ValidationError>>> {
    valid::Validator::new(valid::ValidationFlags::all(), caps).subgroup_stages(valid::ShaderStages::all()).subgroup_operations(valid::SubgroupOperationSet::all()).validate(m)
}
// (an error with what caused it, in one line)
fn why(e: &dyn std::error::Error) -> String { let mut s = e.to_string(); let mut e = e.source(); while let Some(x) = e { s += &format!(": {x}"); e = x.source(); } s }
/// A SPIR-V module as WGSL, as naga's command line makes it with --keep-coordinate-space
pub fn of(spirv: &[u8]) -> Result<String, String> {
    let m = front::spv::parse_u8_slice(spirv, &front::spv::Options { adjust_coordinate_space: false, strict_capabilities: false, block_ctx_dump_prefix: None }).map_err(|e| why(&e))?;
    let info = checked(&m, back::wgsl::supported_capabilities()).map_err(|e| why(&*e))?;
    back::wgsl::write_string(&m, &info, back::wgsl::WriterFlags::empty()).map_err(|e| why(&e))
}
/// WGSL read and checked: an error says what is wrong
pub fn check(text: &[u8]) -> Result<(), String> {
    let text = std::str::from_utf8(text).map_err(|e| e.to_string())?; let m = front::wgsl::parse_str(text).map_err(|e| e.emit_to_string(text))?;
    checked(&m, valid::Capabilities::all() - valid::Capabilities::TEXTURE_EXTERNAL).map_err(|e| e.emit_to_string(text)).map(|_| ())
}
