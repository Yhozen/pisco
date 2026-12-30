// SPDX-License-Identifier: GPL-2.0-or-later
//! WebGPU for the native host, on wgpu, with what a browser does not have: acceleration structures and ray queries in
//! WGSL (`enable wgpu_ray_query;`). web/gpu/native.mjs is the other half: it has WebGPU's objects, and says here what
//! they are by number.
//!
//! - An object is a number JavaScript chose (a place in `Host::objects`). What makes one takes its descriptor as JSON,
//!   an object in it as its number; a buffer, a bind group and what is called often take plain numbers.
//! - A command encoder is a list of words JavaScript wrote (commands.rs), run at the submit: a draw crosses nothing.
//! - What is answered later (a buffer mapped, work done, a pipeline made on a thread, an error no scope took) is put in
//!   `events`, and JavaScript is called to take them. A thread waits for each submission in turn.
mod auto;
mod commands;
mod describe;
mod sound;
mod window;
use napi::bindgen_prelude::*;
use napi::threadsafe_function::{ThreadsafeFunction, ThreadsafeFunctionCallMode};
use napi_derive::napi;
use serde_json::{json, Value};
use std::sync::{atomic::{AtomicBool, Ordering}, mpsc, Arc, Mutex, OnceLock};

/// An object of WebGPU's by its number
#[derive(Clone)]
pub enum Object {
    None,
    Buffer(wgpu::Buffer),
    Texture(wgpu::Texture),
    View(wgpu::TextureView),
    Sampler(wgpu::Sampler),
    Shader(Arc<Shader>),
    GroupLayout(wgpu::BindGroupLayout),
    Layout(wgpu::PipelineLayout),
    Group(wgpu::BindGroup),
    Render(wgpu::RenderPipeline),
    Compute(wgpu::ComputePipeline),
    Queries(wgpu::QuerySet),
    /// a bottom level structure, and the sizes of its geometries as it was made (a build names them again)
    Blas(wgpu::Blas, Arc<Vec<wgpu::BlasTriangleGeometrySizeDescriptor>>),
    /// a top level structure (what is built into it is set on it first)
    Tlas(Arc<Mutex<wgpu::Tlas>>),
}

/// A shader module, and its WGSL read (when a default layout asks for it: auto.rs)
pub struct Shader { pub module: wgpu::ShaderModule, code: String, read: OnceLock<Option<auto::Read>> }
impl Shader { pub fn read(&self) -> Option<&auto::Read> { self.read.get_or_init(|| auto::read(&self.code)).as_ref() } }

enum Wait { For(wgpu::SubmissionIndex), Look }
type Wake = ThreadsafeFunction<(), (), (), Status, false, true>;
struct Events { list: Mutex<Vec<Value>>, called: AtomicBool, wake: Wake }
impl Events {
    fn say(&self, e: Value) {
        self.list.lock().unwrap().push(e);
        if !self.called.swap(true, Ordering::AcqRel) { self.wake.call((), ThreadsafeFunctionCallMode::NonBlocking); }
    }
}

pub struct Host { pub device: wgpu::Device, pub queue: wgpu::Queue, pub objects: Vec<Object>, waits: mpsc::Sender<Wait>, scopes: Vec<wgpu::ErrorScopeGuard>, submitted: bool, dx12: bool }
struct Opened { adapter: wgpu::Adapter, instance: wgpu::Instance }
thread_local! {
    static OPENED: std::cell::RefCell<Option<Opened>> = const { std::cell::RefCell::new(None) };
    static HOST: std::cell::RefCell<Option<Host>> = const { std::cell::RefCell::new(None) };
}
static EVENTS: OnceLock<Events> = OnceLock::new();

pub fn bad<T>(what: impl Into<String>) -> Result<T> { Err(Error::from_reason(what.into())) }
fn with<T>(f: impl FnOnce(&mut Host) -> Result<T>) -> Result<T> {
    HOST.with(|h| match h.borrow_mut().as_mut() { Some(h) => f(h), None => bad("no device") })
}
macro_rules! getter { ($name:ident, $kind:ident, $t:ty) => {
    pub fn $name(&self, id: u32) -> Result<&$t> {
        match self.objects.get(id as usize) { Some(Object::$kind(o)) => Ok(o), _ => bad(format!("object {id} is not a {}", stringify!($kind))) }
    }
} }
impl Host {
    getter!(buffer, Buffer, wgpu::Buffer);
    getter!(texture, Texture, wgpu::Texture);
    getter!(view, View, wgpu::TextureView);
    getter!(sampler, Sampler, wgpu::Sampler);
    getter!(shader, Shader, Arc<Shader>);
    getter!(group_layout, GroupLayout, wgpu::BindGroupLayout);
    getter!(layout, Layout, wgpu::PipelineLayout);
    getter!(group, Group, wgpu::BindGroup);
    getter!(render, Render, wgpu::RenderPipeline);
    getter!(compute, Compute, wgpu::ComputePipeline);
    getter!(queries, Queries, wgpu::QuerySet);
    getter!(tlas, Tlas, Arc<Mutex<wgpu::Tlas>>);
    fn put(&mut self, id: u32, o: Object) {
        let i = id as usize;
        if self.objects.len() <= i { self.objects.resize(i + 1, Object::None); }
        self.objects[i] = o;
    }
}

fn names(f: wgpu::Features) -> Vec<String> { f.iter_names().filter_map(|(_, b)| b.as_str().map(String::from)).collect() }
// WebGPU's texture-formats-tier1, which wgpu 31 has not by that name: what it adds is there with these two, on a GPU whose
// shaders can write each of its formats
const TIER1: &str = "texture-formats-tier1";
const TIER1_IS: wgpu::Features = wgpu::Features::TEXTURE_ADAPTER_SPECIFIC_FORMAT_FEATURES.union(wgpu::Features::TEXTURE_FORMAT_16BIT_NORM);
fn tier1(a: &wgpu::Adapter) -> bool {
    use wgpu::TextureFormat::*;
    a.features().contains(TIER1_IS) && [R8Unorm, R8Snorm, R8Uint, R8Sint, Rg8Unorm, Rg8Snorm, Rg8Uint, Rg8Sint, R16Unorm, R16Snorm, R16Uint, R16Sint, R16Float, Rg16Unorm, Rg16Snorm, Rg16Uint, Rg16Sint, Rg16Float,
        Rgba16Unorm, Rgba16Snorm, Rgb10a2Uint, Rgb10a2Unorm, Rg11b10Ufloat].into_iter().all(|f| a.get_texture_format_features(f).allowed_usages.contains(wgpu::TextureUsages::STORAGE_BINDING))
}
// the formats one shader may read and write of a storage texture (WebGPU has a list of them, texture-formats-tier2; this is the GPU's own)
fn read_write(a: &wgpu::Adapter, f: wgpu::Features) -> Vec<Value> {
    use wgpu::TextureFormat::*;
    if !f.contains(wgpu::Features::TEXTURE_ADAPTER_SPECIFIC_FORMAT_FEATURES) { return vec![]; }
    [R8Unorm, R8Snorm, R8Uint, R8Sint, Rg8Unorm, Rg8Snorm, Rg8Uint, Rg8Sint, Rgba8Unorm, Rgba8Snorm, Rgba8Uint, Rgba8Sint, R16Unorm, R16Snorm, R16Uint, R16Sint, R16Float, Rg16Unorm, Rg16Snorm, Rg16Uint, Rg16Sint, Rg16Float,
        Rgba16Unorm, Rgba16Snorm, Rgba16Uint, Rgba16Sint, Rgba16Float, R32Uint, R32Sint, R32Float, Rg32Uint, Rg32Sint, Rg32Float, Rgba32Uint, Rgba32Sint, Rgba32Float, Rgb10a2Uint, Rgb10a2Unorm, Rg11b10Ufloat].into_iter()
        .filter(|&t| f.contains(t.required_features()) && a.get_texture_format_features(t).flags.contains(wgpu::TextureFormatFeatureFlags::STORAGE_READ_WRITE)).filter_map(|t| serde_json::to_value(t).ok()).collect()
}
fn about(a: &wgpu::Adapter, f: wgpu::Features, l: wgpu::Limits, tier1: bool) -> String {
    let info = a.get_info();
    let mut has = names(f); if tier1 { has.push(TIER1.into()); }
    json!({ "name": info.name, "driver": info.driver, "driverInfo": info.driver_info, "backend": format!("{:?}", info.backend).to_lowercase(), "type": format!("{:?}", info.device_type),
        "readWrite": read_write(a, f), "features": has, "limits": serde_json::to_value(l).unwrap_or(Value::Null) }).to_string()
}

/// An adapter: `{ backend: "vulkan" | "dx12" | "metal" | "gl", name: a part of its name }`, both optional. The first
/// that has ray queries, a discrete GPU before the others. Returns what it is, its features and limits.
#[napi]
pub fn open(options: String, wake: Function<(), ()>) -> Result<String> {
    let o: Value = serde_json::from_str(&options).map_err(|e| Error::from_reason(e.to_string()))?;
    let wake = wake.build_threadsafe_function().weak::<true>().build()?;
    let _ = EVENTS.set(Events { list: Mutex::new(vec![]), called: AtomicBool::new(false), wake });
    let mut d = wgpu::InstanceDescriptor::new_without_display_handle();
    d.backends = match o["backend"].as_str() {
        Some("vulkan") => wgpu::Backends::VULKAN, Some("dx12") => wgpu::Backends::DX12, Some("metal") => wgpu::Backends::METAL, Some("gl") => wgpu::Backends::GL,
        Some(b) => return bad(format!("no back end {b} (vulkan, dx12, metal, gl)")), None => wgpu::Backends::PRIMARY,
    };
    // (Direct3D 12's ray queries need Microsoft's newer compiler: `dxc`, the path of its DLL)
    if let Some(p) = o["dxc"].as_str() { d.backend_options.dx12.shader_compiler = wgpu::Dx12Compiler::DynamicDxc { dxc_path: p.to_string() }; }
    let instance = wgpu::Instance::new(d);
    let mut all: Vec<_> = pollster::block_on(instance.enumerate_adapters(wgpu::Backends::all())).into_iter()
        .filter(|a| o["name"].as_str().is_none_or(|n| a.get_info().name.to_lowercase().contains(&n.to_lowercase()))).collect();
    all.sort_by_key(|a| (!a.features().contains(wgpu::Features::EXPERIMENTAL_RAY_QUERY), match a.get_info().device_type { wgpu::DeviceType::DiscreteGpu => 0, wgpu::DeviceType::IntegratedGpu => 1, wgpu::DeviceType::VirtualGpu => 2, _ => 3 }));
    let Some(adapter) = all.into_iter().next() else { return bad("no GPU found") };
    let s = about(&adapter, adapter.features(), adapter.limits(), tier1(&adapter));
    OPENED.with(|a| *a.borrow_mut() = Some(Opened { adapter, instance }));
    Ok(s)
}

/// The adapter's device: `{ features: [names], limits: { name: number } }`. Returns what it has.
#[napi]
pub fn request(options: String) -> Result<String> {
    let o: Value = serde_json::from_str(&options).map_err(|e| Error::from_reason(e.to_string()))?;
    let mut features = wgpu::Features::empty();
    for f in o["features"].as_array().into_iter().flatten().filter_map(Value::as_str) {
        features |= if f == TIER1 { TIER1_IS } else { f.parse::<wgpu::Features>().map_err(|_| Error::from_reason(format!("no feature {f}")))? };
    }
    let (device, queue, s, dx12) = OPENED.with(|a| {
        let a = a.borrow(); let Some(a) = a.as_ref() else { return bad("no adapter") };
        // (what the page did not ask for is WebGPU's default, but for what only this host has: the ray queries' limits)
        let mut limits = serde_json::to_value(wgpu::Limits::default()).unwrap(); let had = serde_json::to_value(a.adapter.limits()).unwrap();
        for (k, v) in o["limits"].as_object().into_iter().flatten() { limits[k] = v.clone(); }
        for (k, v) in had.as_object().unwrap() { if k.contains("las") && !k.starts_with("maxClass") || k.to_lowercase().contains("accelerationstructure") { limits[k] = v.clone(); } }
        let limits: wgpu::Limits = serde_json::from_value(limits).map_err(|e| Error::from_reason(e.to_string()))?;
        let experimental = features.intersects(wgpu::Features::all_experimental_mask());
        let (d, q) = pollster::block_on(a.adapter.request_device(&wgpu::DeviceDescriptor {
            label: Some("pisco"), required_features: features, required_limits: limits,
            // SAFETY: the experimental features' rules are kept here: a structure is built before a shader reads it (web/gpu/rays.js)
            experimental_features: if experimental { unsafe { wgpu::ExperimentalFeatures::enabled() } } else { wgpu::ExperimentalFeatures::disabled() },
            ..Default::default()
        })).map_err(|e| Error::from_reason(e.to_string()))?;
        let s = about(&a.adapter, d.features(), d.limits(), d.features().contains(TIER1_IS)); Ok((d, q, s, a.adapter.get_info().backend == wgpu::Backend::Dx12))
    })?;
    device.on_uncaptured_error(Arc::new(|e: wgpu::Error| { if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "error", "message": text(&e) })); } }));
    device.set_device_lost_callback(|why, message| { if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "lost", "why": format!("{why:?}"), "message": message })); } });
    let (waits, todo) = mpsc::channel(); let d = device.clone();
    std::thread::Builder::new().name("gpu waits".into()).spawn(move || {
        for w in todo {
            let _ = match w { Wait::For(i) => d.poll(wgpu::PollType::Wait { submission_index: Some(i), timeout: None }), Wait::Look => d.poll(wgpu::PollType::Poll) };
        }
    }).map_err(|e| Error::from_reason(e.to_string()))?;
    HOST.with(|h| *h.borrow_mut() = Some(Host { device, queue, objects: vec![], waits, scopes: vec![], submitted: false, dx12 }));
    Ok(s)
}

pub fn text(e: &wgpu::Error) -> String { match e { wgpu::Error::OutOfMemory { .. } => "out of memory".into(), wgpu::Error::Validation { description, .. } | wgpu::Error::Internal { description, .. } => description.clone() } }

/// What happened since the last call, as JSON
#[napi]
pub fn take() -> String {
    let Some(e) = EVENTS.get() else { return "[]".into() };
    e.called.store(false, Ordering::Release);
    Value::Array(std::mem::take(&mut *e.list.lock().unwrap())).to_string()
}

/// An object made from its descriptor (describe.rs)
#[napi]
pub fn create(kind: String, id: u32, desc: String) -> Result<()> {
    let d: Value = serde_json::from_str(&desc).map_err(|e| Error::from_reason(e.to_string()))?;
    with(|h| { let o = describe::make(h, &kind, &d)?; h.put(id, o); Ok(()) })
}
/// A pipeline made on a thread of its own: `{ what: "made", id, error }` once it is there
#[napi]
pub fn create_later(kind: String, id: u32, desc: String) -> Result<()> {
    let d: Value = serde_json::from_str(&desc).map_err(|e| Error::from_reason(e.to_string()))?;
    with(|h| {
        let job = describe::pipeline(h, &kind, &d)?; let device = h.device.clone();
        std::thread::Builder::new().name("pipeline".into()).stack_size(8 << 20).spawn(move || {
            let scope = device.push_error_scope(wgpu::ErrorFilter::Validation); let inner = device.push_error_scope(wgpu::ErrorFilter::Internal);
            let o = job(&device);
            let e = [pollster::block_on(inner.pop()), pollster::block_on(scope.pop())].into_iter().flatten().next().map(|e| text(&e));
            MADE.lock().unwrap().push((id, o));
            if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "made", "id": id, "error": e })); }
        }).map_err(|e| Error::from_reason(e.to_string()))?;
        Ok(())
    })
}
static MADE: Mutex<Vec<(u32, Object)>> = Mutex::new(vec![]);
/// Puts the pipelines threads made in their places (before JavaScript uses one)
#[napi]
pub fn place() -> Result<()> { with(|h| { for (id, o) in std::mem::take(&mut *MADE.lock().unwrap()) { h.put(id, o); } Ok(()) }) }

#[napi]
pub fn shader(id: u32, code: String, label: String) -> Result<()> {
    with(|h| {
        let d = wgpu::ShaderModuleDescriptor { label: Some(&label), source: wgpu::ShaderSource::Wgsl(code.as_str().into()) };
        // Two of wgpu's checks are left out; those of an index into a buffer or an array stay.
        // - The counter it puts into every loop, so that none runs for ever. With it NVIDIA's Vulkan compiler (seen on an RTX
        //   5080) gets a loop of Metro Exodus Enhanced wrong: its fog's lights after the first were all read as light 0, and
        //   the shaft of light in the first tunnel was missing. An app's own driver counts no loops either.
        // - On Direct3D 12, whether a ray query was started. naga 31's HLSL keeps a query's state across its next
        //   rayQueryInitialize ("finished" stays set), so of the rays a loop starts only the first is traced. (naga's main
        //   branch has it right: the next wgpu)
        let checks = wgpu::ShaderRuntimeChecks { force_loop_bounding: false, ray_query_initialization_tracking: !h.dx12, ..wgpu::ShaderRuntimeChecks::checked() };
        // SAFETY: the shaders are the app's, written for a driver that has neither check: its loops end and its queries are started
        let m = unsafe { h.device.create_shader_module_trusted(d, checks) };
        h.put(id, Object::Shader(Arc::new(Shader { module: m, code, read: OnceLock::new() }))); Ok(())
    })
}
/// A shader module's messages, as JSON
#[napi]
pub fn shader_info(id: u32) -> Result<String> {
    with(|h| {
        let i = pollster::block_on(h.shader(id)?.module.get_compilation_info());
        Ok(Value::Array(i.messages.iter().map(|m| json!({ "type": format!("{:?}", m.message_type).to_lowercase(), "message": m.message, "lineNum": m.location.map_or(0, |l| l.line_number), "linePos": m.location.map_or(0, |l| l.line_position) })).collect()).to_string())
    })
}

#[napi]
pub fn buffer(id: u32, size: f64, usage: u32, mapped: bool, label: String) -> Result<()> {
    with(|h| {
        let b = h.device.create_buffer(&wgpu::BufferDescriptor { label: Some(&label), size: size as u64, usage: describe::uses(usage), mapped_at_creation: mapped });
        h.put(id, Object::Buffer(b)); Ok(())
    })
}
/// Maps bytes of a buffer: `{ what: "mapped", id, error }` once they are
#[napi]
pub fn map(id: u32, write: bool, offset: f64, size: f64) -> Result<()> {
    with(|h| {
        let (a, n) = (offset as u64, size as u64);
        h.buffer(id)?.slice(a..a + n).map_async(if write { wgpu::MapMode::Write } else { wgpu::MapMode::Read }, move |r| {
            if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "mapped", "id": id, "error": r.err().map(|e| e.to_string()) })); }
        });
        let _ = h.waits.send(Wait::Look); Ok(())
    })
}
/// The bytes of a mapped buffer from an offset on
#[napi]
pub fn read(id: u32, offset: f64, mut into: Uint8Array) -> Result<()> {
    with(|h| {
        let a = offset as u64; let v = h.buffer(id)?.slice(a..a + into.len() as u64).get_mapped_range().map_err(|e| Error::from_reason(e.to_string()))?;
        // SAFETY: the array is the caller's own, new and not shared
        unsafe { into.as_mut() }.copy_from_slice(&v); Ok(())
    })
}
/// Bytes into a mapped buffer
#[napi]
pub fn fill(id: u32, offset: f64, from: Uint8Array) -> Result<()> {
    with(|h| {
        let a = offset as u64; let mut v = h.buffer(id)?.slice(a..a + from.len() as u64).get_mapped_range_mut().map_err(|e| Error::from_reason(e.to_string()))?;
        v.copy_from_slice(&from); Ok(())
    })
}
#[napi]
pub fn unmap(id: u32) -> Result<()> { with(|h| { h.buffer(id)?.unmap(); Ok(()) }) }

/// A bind group: the layout's number, then five numbers a binding: its place, what it is (0 a buffer, 1 a view, 2 a
/// sampler, 3 a top level structure), the object's number, a buffer's offset, its size (0: the rest)
#[napi]
pub fn group(id: u32, layout: u32, items: Float64Array, label: String) -> Result<()> {
    with(|h| {
        let tlases: Vec<_> = items.chunks_exact(5).filter(|i| i[1] == 3.0).map(|i| h.tlas(i[2] as u32).map(|t| t.lock().unwrap())).collect::<Result<_>>()?;
        let mut t = tlases.iter(); let mut entries = Vec::with_capacity(items.len() / 5);
        for i in items.chunks_exact(5) {
            let o = i[2] as u32;
            entries.push(wgpu::BindGroupEntry { binding: i[0] as u32, resource: match i[1] as u32 {
                0 => wgpu::BindingResource::Buffer(wgpu::BufferBinding { buffer: h.buffer(o)?, offset: i[3] as u64, size: std::num::NonZeroU64::new(i[4] as u64) }),
                1 => wgpu::BindingResource::TextureView(h.view(o)?),
                2 => wgpu::BindingResource::Sampler(h.sampler(o)?),
                _ => t.next().unwrap().as_binding(),
            } });
        }
        let g = h.device.create_bind_group(&wgpu::BindGroupDescriptor { label: Some(&label), layout: h.group_layout(layout)?, entries: &entries });
        drop(entries); drop(tlases); h.put(id, Object::Group(g)); Ok(())
    })
}
/// A pipeline's bind group layout, as an object
#[napi]
pub fn pipeline_layout(id: u32, pipeline: u32, index: u32) -> Result<()> {
    with(|h| {
        let l = match h.objects.get(pipeline as usize) { Some(Object::Render(p)) => p.get_bind_group_layout(index), Some(Object::Compute(p)) => p.get_bind_group_layout(index), _ => return bad("not a pipeline") };
        h.put(id, Object::GroupLayout(l)); Ok(())
    })
}

#[napi]
pub fn write_buffer(id: u32, offset: f64, from: Uint8Array) -> Result<()> { with(|h| { h.queue.write_buffer(h.buffer(id)?, offset as u64, &from); Ok(()) }) }
/// texture, level, aspect (0 all, 1 stencil, 2 depth), x, y, z, offset into the bytes, bytes a row, rows an image (0: not said), width, height, layers
#[napi]
pub fn write_texture(at: Float64Array, from: Uint8Array) -> Result<()> {
    with(|h| {
        let n = |k: usize| at[k] as u32;
        h.queue.write_texture(wgpu::TexelCopyTextureInfo { texture: h.texture(n(0))?, mip_level: n(1), origin: wgpu::Origin3d { x: n(3), y: n(4), z: n(5) }, aspect: describe::aspect(n(2)) },
            &from, wgpu::TexelCopyBufferLayout { offset: at[6] as u64, bytes_per_row: Some(n(7)).filter(|x| *x != 0), rows_per_image: Some(n(8)).filter(|x| *x != 0) }, wgpu::Extent3d { width: n(9), height: n(10), depth_or_array_layers: n(11) });
        Ok(())
    })
}
/// The lists of commands of some encoders, each its length in words and then its words (commands.rs), run as one submission
#[napi]
pub fn submit(words: Uint32Array) -> Result<()> {
    with(|h| {
        let mut buffers = vec![]; let mut rest: &[u32] = &words;
        while let Some((n, w)) = rest.split_first() { let (list, more) = w.split_at(*n as usize); buffers.push(commands::encode(h, list)?); rest = more; }
        h.submitted = true;
        let _ = h.waits.send(h.queue.submit(buffers).map_or(Wait::Look, Wait::For)); Ok(())
    })
}
/// `{ what: "done", id }` once the work submitted so far is. (wgpu never says so before the first submission: an empty one)
#[napi]
pub fn done(id: u32) -> Result<()> {
    with(|h| {
        if !h.submitted { h.submitted = true; if let Some(i) = h.queue.submit([]) { let _ = h.waits.send(Wait::For(i)); } } h.queue.on_submitted_work_done(move || { if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "done", "id": id })); } }); let _ = h.waits.send(Wait::Look); Ok(()) })
}

/// Lets objects go (their numbers are free again)
#[napi]
pub fn forget(ids: Uint32Array) -> Result<()> { with(|h| { for i in ids.iter() { if let Some(o) = h.objects.get_mut(*i as usize) { *o = Object::None; } } Ok(()) }) }
/// WebGPU's destroy() of a buffer, a texture or a query set
#[napi]
pub fn destroy(id: u32) -> Result<()> {
    with(|h| { match h.objects.get(id as usize) { Some(Object::Buffer(b)) => b.destroy(), Some(Object::Texture(t)) => t.destroy(), Some(Object::Queries(q)) => q.destroy(), _ => {} } Ok(()) })
}

#[napi]
pub fn push_scope(filter: String) -> Result<()> {
    with(|h| { let s = h.device.push_error_scope(match filter.as_str() { "out-of-memory" => wgpu::ErrorFilter::OutOfMemory, "internal" => wgpu::ErrorFilter::Internal, _ => wgpu::ErrorFilter::Validation }); h.scopes.push(s); Ok(()) })
}
/// The error the scope took, or null
#[napi]
pub fn pop_scope() -> Result<Option<String>> {
    let s = with(|h| match h.scopes.pop() { Some(s) => Ok(s), None => bad("no error scope") })?;
    Ok(pollster::block_on(s.pop()).map(|e| text(&e)))
}
