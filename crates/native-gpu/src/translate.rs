// SPDX-License-Identifier: GPL-2.0-or-later
//! The tools that make WGSL of a Direct3D 12 shader while an app runs (web/gpu/dxil-translate.js has the steps between them):
//! dxil-spirv, a library of its own beside the add-on (tools/dxil-wgsl/dxil2spv.cpp), and naga, which wgpu has anyway.
//! Each works on one of Node's worker threads.
use crate::bad;
use napi::bindgen_prelude::*;
use napi_derive::napi;
use std::{ffi::{c_char, c_void, CStr, CString}, sync::OnceLock};

type Told = extern "C" fn(*mut c_void, *const u32, usize, *const c_char);
type Run = unsafe extern "C" fn(*const c_void, usize, *const c_char, Told, *mut c_void);
static LIBRARY: OnceLock<(libloading::Library, Run)> = OnceLock::new();

/// The library's file; false when it cannot be loaded
#[napi]
pub fn dxil_library(path: String) -> bool {
    if LIBRARY.get().is_some() { return true; }
    // SAFETY: the file is the build's own; it runs nothing as it is loaded, and the function is as declared
    let loaded = unsafe { libloading::Library::new(path).and_then(|l| { let f = *l.get::<Run>(b"pisco_dxil2spv\0")?; Ok((l, f)) }) };
    loaded.is_ok_and(|l| { let _ = LIBRARY.set(l); true })
}
fn module(bytes: &[u8], entry: Option<&str>) -> Result<(Vec<u8>, String)> {
    let Some((_, run)) = LIBRARY.get() else { return bad("no library for DXIL") };
    extern "C" fn told(to: *mut c_void, words: *const u32, n: usize, said: *const c_char) {
        // SAFETY: `to` is the place below, the words and the text are there until this returns
        unsafe { *(to as *mut Option<(Option<Vec<u8>>, String)>) = Some(((!words.is_null()).then(|| std::slice::from_raw_parts(words as *const u8, 4 * n).to_vec()), CStr::from_ptr(said).to_string_lossy().into_owned())); }
    }
    let entry = entry.map(CString::new).transpose().map_err(|e| Error::from_reason(e.to_string()))?;
    let mut to: Option<(Option<Vec<u8>>, String)> = None;
    // SAFETY: the container's bytes and the name stay for the call
    unsafe { run(bytes.as_ptr() as _, bytes.len(), entry.as_ref().map_or(std::ptr::null(), |e| e.as_ptr()), told, &mut to as *mut _ as _) };
    match to { Some((Some(words), json)) => Ok((words, json)), Some((None, why)) => bad(format!("dxil-spirv: {why}")), None => bad("dxil-spirv said nothing") }
}

#[napi(object)]
pub struct Module { pub spirv: Uint8Array, pub json: String }
pub struct Dxil(Vec<u8>, Option<String>);
impl Task for Dxil {
    type Output = (Vec<u8>, String); type JsValue = Module;
    fn compute(&mut self) -> Result<Self::Output> { module(&self.0, self.1.as_deref()) }
    fn resolve(&mut self, _: Env, (words, json): Self::Output) -> Result<Module> { Ok(Module { spirv: words.into(), json }) }
}
/// A DXIL container's shader (of a library: the one named) as SPIR-V, and what dxil2spv says of it
#[napi]
pub fn dxil(container: Uint8Array, entry: Option<String>) -> AsyncTask<Dxil> { AsyncTask::new(Dxil(container.to_vec(), entry)) }
/// The same at once
#[napi]
pub fn dxil_now(container: Uint8Array, entry: Option<String>) -> Result<Module> { module(&container, entry.as_deref()).map(|(words, json)| Module { spirv: words.into(), json }) }

fn valid(m: &naga::Module, caps: naga::valid::Capabilities) -> std::result::Result<naga::valid::ModuleInfo, Box<naga::WithSpan<naga::valid::ValidationError>>> {
    naga::valid::Validator::new(naga::valid::ValidationFlags::all(), caps).subgroup_stages(naga::valid::ShaderStages::all()).subgroup_operations(naga::valid::SubgroupOperationSet::all()).validate(m)
}
// (an error with what caused it, in one line)
fn why(e: &dyn std::error::Error) -> String { let mut s = e.to_string(); let mut e = e.source(); while let Some(x) = e { s += &format!(": {x}"); e = x.source(); } s }
pub struct Naga(Vec<u8>, bool);
impl Task for Naga {
    type Output = String; type JsValue = String;
    // (as naga's command line does it, with --keep-coordinate-space)
    fn compute(&mut self) -> Result<String> {
        let no = |e: String| Error::from_reason(format!("naga: {e}")); let bytes = std::mem::take(&mut self.0);
        if self.1 {
            let text = String::from_utf8(bytes).map_err(|e| no(e.to_string()))?; let m = naga::front::wgsl::parse_str(&text).map_err(|e| no(e.emit_to_string(&text)))?;
            valid(&m, naga::valid::Capabilities::all() - naga::valid::Capabilities::TEXTURE_EXTERNAL).map_err(|e| no(e.emit_to_string(&text)))?; return Ok(String::new());
        }
        let m = naga::front::spv::parse_u8_slice(&bytes, &naga::front::spv::Options { adjust_coordinate_space: false, strict_capabilities: false, block_ctx_dump_prefix: None }).map_err(|e| no(why(&e)))?;
        let info = valid(&m, naga::back::wgsl::supported_capabilities()).map_err(|e| no(why(&*e)))?;
        naga::back::wgsl::write_string(&m, &info, naga::back::wgsl::WriterFlags::empty()).map_err(|e| no(why(&e)))
    }
    fn resolve(&mut self, _: Env, s: String) -> Result<String> { Ok(s) }
}
/// A SPIR-V module as WGSL
#[napi]
pub fn wgsl_of(spirv: Uint8Array) -> AsyncTask<Naga> { AsyncTask::new(Naga(spirv.to_vec(), false)) }
/// WGSL read and checked by naga: an error says what is wrong
#[napi]
pub fn wgsl_check(text: String) -> AsyncTask<Naga> { AsyncTask::new(Naga(text.into_bytes(), true)) }
