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
//! - The device is a thread's own (`Host`, the thread "gpu"): what JavaScript calls is a job in its queue, done in the order it
//!   was called, so the page's thread goes on while a frame's commands are encoded and sent, or while the window has no
//!   image free. Jobs are handed over together, at a submit and where an answer is waited for (`later`). What goes wrong
//!   in one is an `error` event. A buffer that is mapped is read where it is, past the queue (MAPPED).
mod auto;
mod commands;
mod describe;
mod order;
mod line;
mod load;
mod raw;
mod rest;
mod twins;
mod sound;
mod translate;
mod window;
use napi::bindgen_prelude::*;
use napi::threadsafe_function::{ThreadsafeFunction, ThreadsafeFunctionCallMode};
use napi_derive::napi;
use serde_json::{json, Value};
use std::collections::BTreeMap;
use std::sync::{atomic::{AtomicBool, Ordering}, mpsc, Arc, Mutex, OnceLock};

/// An object of WebGPU's by its number
#[derive(Clone)]
pub enum Object {
    None,
    Buffer(wgpu::Buffer),
    Texture(wgpu::Texture),
    View(wgpu::TextureView),
    /// (a view of a volume's slices as layers, the volume, and which level of it: twins.rs)
    Flat(wgpu::TextureView, wgpu::Texture, u32),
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
pub struct Shader { pub module: wgpu::ShaderModule, code: String, checks: wgpu::ShaderRuntimeChecks, read: OnceLock<Option<auto::Read>> }
impl Shader {
    pub fn read(&self) -> Option<&auto::Read> { self.read.get_or_init(|| auto::read(&self.code)).as_ref() }
    /// The module with a pipeline's values for its overrides written into the WGSL, when it has any: naga 31 puts them in
    /// itself (back/pipeline_constants.rs), and makes some functions wrong as it does ("Expression can't be introduced -
    /// it's already in scope": four shaders of Metro Exodus). None: as it is
    pub fn with(&self, device: &wgpu::Device, values: &[(String, f64)]) -> Option<wgpu::ShaderModule> {
        let code = overridden(&self.code, values)?;
        // SAFETY: as in shader(): the same code, with constants in place of overrides
        Some(unsafe { device.create_shader_module_trusted(wgpu::ShaderModuleDescriptor { label: None, source: wgpu::ShaderSource::Wgsl(code.into()) }, self.checks) })
    }
}
/// WGSL with each `override name: type = default;` (`@id(n)` before it or not) a constant: the value given by its name or its
/// number, else its default. None where there is none, or one that is written otherwise
fn overridden(code: &str, values: &[(String, f64)]) -> Option<String> {
    let mut out = String::with_capacity(code.len()); let mut any = false;
    for line in code.split_inclusive('\n') {
        let (id, rest) = match line.strip_prefix("@id(") { Some(x) => { let (n, rest) = x.split_once(')')?; (Some(n.trim()), rest.trim_start()) } None => (None, line) };
        let Some(rest) = rest.strip_prefix("override ") else { out.push_str(line); continue };
        if rest.split_once(';').is_some_and(|(_, more)| { let more = more.trim_start(); !more.is_empty() && !more.starts_with("//") }) { return None; }   // (more on the line)
        let (name, rest) = rest.split_once(':')?; let (ty, end) = rest.split_once([';', '='])?; let (name, ty) = (name.trim(), ty.trim());
        let given = values.iter().find(|(k, _)| k == name || Some(k.as_str()) == id).map(|(_, v)| *v);
        any = true;
        let Some(v) = given else { if !rest.contains('=') { return None } out.push_str(&format!("const {name}: {ty} ={end}")); continue };
        let v = match ty { "u32" => format!("{}u", v as u32), "i32" => format!("i32({})", v as i32), "bool" => (v != 0.0).to_string(), "f32" if (v as f32).is_finite() => format!("f32({:?})", v as f32), _ => return None };
        out.push_str(&format!("const {name}: {ty} = {v};\n"));
    }
    any.then_some(out)
}
#[cfg(test)]
mod tests {
    #[test]
    fn overrides() {
        let v = [("a_view".to_string(), 42.0), ("7".to_string(), 1.0), ("k".to_string(), -0.5), ("n".to_string(), -3.0)];
        let code = "override a_view: u32 = 3u;\n@id(7) override yes: bool = false;\noverride k: f32 = 1f;\noverride n: i32;\noverride kept: u32 = 9u;\nfn f() {}\n";
        assert_eq!(super::overridden(code, &v).unwrap(), "const a_view: u32 = 42u;\nconst yes: bool = true;\nconst k: f32 = f32(-0.5);\nconst n: i32 = i32(-3);\nconst kept: u32 = 9u;\nfn f() {}\n");
        assert_eq!(super::overridden("fn f() {}\n", &v), None); assert_eq!(super::overridden("override gone: u32;\n", &v), None); assert_eq!(super::overridden("override k: f32; override n: i32;\n", &v), None);
    }
}

enum Wait { For(wgpu::SubmissionIndex, u64), Look }
/// A semaphore of ours that each submission signals with its number (Vulkan). wgpu's own wait keeps a lock (its "snatchable"
/// one) until the GPU is there, and a buffer's destroy() needs that lock: so the thread that sends stood still at each destroy()
/// until the GPU had caught up, and the GPU then stood idle until more was sent. Waited for here, without it
#[derive(Clone)]
struct Done { device: ash::Device, semaphore: ash::vk::Semaphore }
impl Done {
    fn of(queue: &wgpu::Queue) -> Option<Self> {
        use ash::vk;
        // SAFETY: the device is wgpu's, which has timeline semaphores (its own fence is one), and lives as long as the process
        unsafe {
            let device = queue.as_hal::<wgpu::hal::api::Vulkan>()?.raw_device().clone();
            let mut kind = vk::SemaphoreTypeCreateInfo::default().semaphore_type(vk::SemaphoreType::TIMELINE);
            let semaphore = device.create_semaphore(&vk::SemaphoreCreateInfo::default().push_next(&mut kind), None).ok()?; Some(Done { device, semaphore })
        }
    }
    /// The next submission signals it with this number
    fn signal(&self, queue: &wgpu::Queue, n: u64) { if let Some(q) = unsafe { queue.as_hal::<wgpu::hal::api::Vulkan>() } { q.add_signal_semaphore(self.semaphore, Some(n)); } }
    fn wait(&self, n: u64) {
        let (s, n) = ([self.semaphore], [n]);
        // SAFETY: both are the device's own
        let _ = unsafe { self.device.wait_semaphores(&ash::vk::SemaphoreWaitInfo::default().semaphores(&s).values(&n), u64::MAX) };
    }
}
type Wake = ThreadsafeFunction<(), (), (), Status, false, true>;
struct Events { list: Mutex<Vec<Value>>, called: AtomicBool, wake: Wake }
impl Events {
    fn say(&self, e: Value) {
        self.list.lock().unwrap().push(e);
        if !self.called.swap(true, Ordering::AcqRel) { self.wake.call((), ThreadsafeFunctionCallMode::NonBlocking); }
    }
}

// (what a job is given it owns: bytes of the app's are copied first, as the app may write over them)
type Job = Box<dyn FnOnce(&mut Host) -> Result<()> + Send>;
static JOBS: OnceLock<mpsc::Sender<Vec<Job>>> = OnceLock::new();
static MAPPED: Mutex<BTreeMap<u32, wgpu::Buffer>> = Mutex::new(BTreeMap::new());

pub struct Host { pub device: wgpu::Device, pub objects: Vec<Object>, scopes: Vec<wgpu::ErrorScopeGuard>, dx12: bool, ahead: line::Ahead, pub meter: std::cell::RefCell<load::Meter>, pub twins: twins::Twins }
#[global_allocator]
static HEAP: mimalloc::MiMalloc = mimalloc::MiMalloc;
struct Opened { adapter: wgpu::Adapter, instance: wgpu::Instance }
thread_local! {
    static OPENED: std::cell::RefCell<Option<Opened>> = const { std::cell::RefCell::new(None) };
    static WAITING: std::cell::RefCell<Vec<Job>> = const { std::cell::RefCell::new(vec![]) };
}
static EVENTS: OnceLock<Events> = OnceLock::new();

pub fn bad<T>(what: impl Into<String>) -> Result<T> { Err(Error::from_reason(what.into())) }
fn hand() -> Result<()> {
    let jobs = WAITING.with(|w| std::mem::take(&mut *w.borrow_mut())); if jobs.is_empty() { return Ok(()); }
    match JOBS.get() { Some(j) => j.send(jobs).map_err(|_| Error::from_reason("the GPU's thread ended")), None => bad("no device") }
}
/// A job for the GPU's thread, handed over with the next that is wanted soon (or when they are many)
fn job(f: impl FnOnce(&mut Host) -> Result<()> + Send + 'static) -> Result<()> {
    if WAITING.with(|w| { let mut w = w.borrow_mut(); w.push(Box::new(f)); w.len() }) >= 256 { hand() } else { Ok(()) }
}
/// A job, and all before it, now
pub fn now(f: impl FnOnce(&mut Host) -> Result<()> + Send + 'static) -> Result<()> { WAITING.with(|w| w.borrow_mut().push(Box::new(f))); hand() }
/// What a job answers, waited for
fn asked<T: Send + 'static>(f: impl FnOnce(&mut Host) -> Result<T> + Send + 'static) -> Result<T> {
    let (tell, told) = mpsc::channel(); now(move |h| { let _ = tell.send(f(h)); Ok(()) })?;
    told.recv().map_err(|_| Error::from_reason("the GPU's thread ended"))?
}
fn wrong(message: String) { if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "error", "message": message })); } }
fn work(mut h: Host, jobs: mpsc::Receiver<Vec<Job>>) {
    for j in jobs.into_iter().flatten() {
        let r = load::spent(0, || std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| j(&mut h))));
        match r {
            Ok(Ok(())) => {} Ok(Err(e)) => wrong(e.reason.to_string()),
            Err(p) => wrong(format!("wgpu panicked: {}", p.downcast_ref::<String>().map(String::as_str).or(p.downcast_ref::<&str>().copied()).unwrap_or("?"))),
        }
    }
}
macro_rules! getter { ($name:ident, $kind:ident, $t:ty) => {
    pub fn $name(&self, id: u32) -> Result<&$t> {
        match self.objects.get(id as usize) { Some(Object::$kind(o)) => Ok(o), _ => bad(format!("object {id} is not a {}", stringify!($kind))) }
    }
} }
impl Host {
    getter!(buffer, Buffer, wgpu::Buffer);
    getter!(texture, Texture, wgpu::Texture);
    pub fn view(&self, id: u32) -> Result<&wgpu::TextureView> { match self.objects.get(id as usize) { Some(Object::View(v) | Object::Flat(v, ..)) => Ok(v), _ => bad(format!("object {id} is not a View")) } }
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
// whether the 16-bit normalized formats can be filtered (WebGPU says of none that it can)
fn filters16(a: &wgpu::Adapter, f: wgpu::Features) -> bool {
    use wgpu::TextureFormat::*;
    f.contains(wgpu::Features::TEXTURE_FORMAT_16BIT_NORM) && [R16Unorm, R16Snorm, Rg16Unorm, Rg16Snorm, Rgba16Unorm, Rgba16Snorm].into_iter().all(|t| a.get_texture_format_features(t).flags.contains(wgpu::TextureFormatFeatureFlags::FILTERABLE))
}
/// The adapter's own memory in MiB: the largest heap of a Vulkan device's own; 0: not known
fn memory(a: &wgpu::Adapter) -> u64 {
    // SAFETY: a question of a device that is there
    let heaps = unsafe { a.as_hal::<wgpu::hal::api::Vulkan>().map(|a| a.shared_instance().raw_instance().get_physical_device_memory_properties(a.raw_physical_device())) };
    heaps.map_or(0, |m| m.memory_heaps_as_slice().iter().filter(|h| h.flags.contains(ash::vk::MemoryHeapFlags::DEVICE_LOCAL)).map(|h| h.size >> 20).max().unwrap_or(0))
}
fn about(a: &wgpu::Adapter, f: wgpu::Features, l: wgpu::Limits, tier1: bool) -> String {
    let info = a.get_info();
    let mut has = names(f); if tier1 { has.push(TIER1.into()); }
    json!({ "name": info.name, "driver": info.driver, "driverInfo": info.driver_info, "backend": format!("{:?}", info.backend).to_lowercase(), "type": format!("{:?}", info.device_type),
        "readWrite": read_write(a, f), "filters16": filters16(a, f), "volumes": twins::can(&info, f), "orders": order::on(), "memory": memory(a), "waves": [info.subgroup_min_size, info.subgroup_max_size], "features": has, "limits": serde_json::to_value(l).unwrap_or(Value::Null) }).to_string()
}

/// An adapter: `{ backend: "vulkan" | "dx12" | "metal" | "gl", name: a part of its name }`, both optional. The first
/// that has ray queries, a discrete GPU before the others. Returns what it is, its features and limits.
#[napi]
pub fn open(options: String, wake: Function<(), ()>) -> Result<String> {
    rest::fine_sleeps();
    let o: Value = serde_json::from_str(&options).map_err(|e| Error::from_reason(e.to_string()))?;
    let wake = wake.build_threadsafe_function().weak::<true>().build()?;
    let _ = EVENTS.set(Events { list: Mutex::new(vec![]), called: AtomicBool::new(false), wake });
    let mut d = wgpu::InstanceDescriptor::new_without_display_handle();
    d.backends = match o["backend"].as_str() {
        Some("vulkan") => wgpu::Backends::VULKAN, Some("dx12") => wgpu::Backends::DX12, Some("metal") => wgpu::Backends::METAL, Some("gl") => wgpu::Backends::GL,
        Some(b) => return bad(format!("no back end {b} (vulkan, dx12, metal, gl)")), None => wgpu::Backends::PRIMARY,
    };
    // (wgpu's check of an indirect call makes one of more than 65,535 groups a side nothing. Direct3D 12 says as much, and
    // its drivers run it: Unreal Engine builds its global distance field with 160,000. The dx12 back end needs the check
    // for its built-ins)
    if o["backend"].as_str() != Some("dx12") { d.flags.remove(wgpu::InstanceFlags::VALIDATION_INDIRECT_CALL); }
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
        let asked = wgpu::DeviceDescriptor {
            label: Some("pisco"), required_features: features, required_limits: limits,
            // SAFETY: the experimental features' rules are kept here: a structure is built before a shader reads it (web/gpu/rays.js)
            experimental_features: if experimental { unsafe { wgpu::ExperimentalFeatures::enabled() } } else { wgpu::ExperimentalFeatures::disabled() },
            ..Default::default()
        };
        let (d, q) = match order::device(&a.adapter, &asked) { Some(d) => d, None => pollster::block_on(a.adapter.request_device(&asked)).map_err(|e| Error::from_reason(e.to_string()))? };
        let s = about(&a.adapter, d.features(), d.limits(), d.features().contains(TIER1_IS)); Ok((d, q, s, a.adapter.get_info().backend == wgpu::Backend::Dx12))
    })?;
    device.on_uncaptured_error(Arc::new(|e: wgpu::Error| { if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "error", "message": text(&e) })); } }));
    device.set_device_lost_callback(|why, message| { if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "lost", "why": format!("{why:?}"), "message": message })); } });
    let (waits, todo) = mpsc::channel(); let d = device.clone(); let done = Done::of(&queue); let watched = done.clone();
    let over = Arc::new(std::sync::atomic::AtomicU64::new(0)); let lines = mpsc::channel::<line::Work>(); let (past, wake) = (over.clone(), lines.0.clone());
    std::thread::Builder::new().name("gpu waits".into()).spawn(move || {
        for w in todo {
            // (after ours wgpu's own is there within microseconds: the same submission signals both)
            let _ = match w { Wait::For(i, n) => { if let Some(s) = &watched { s.wait(n); } let r = d.poll(wgpu::PollType::Wait { submission_index: Some(i), timeout: None }); past.store(n, Ordering::Release); let _ = wake.send(Box::new(|_| Ok(()))); r } Wait::Look => d.poll(wgpu::PollType::Poll) };
        }
    }).map_err(|e| Error::from_reason(e.to_string()))?;
    // (its error scopes are the thread's that opens them, so the host is made there)
    let (jobs, todo) = mpsc::channel(); if JOBS.set(jobs).is_err() { return bad("there is a device already"); }
    let meter = load::Meter::new(&device, &queue, o["load"].as_u64().unwrap_or(0) as u32).into();
    let ahead = line::Ahead::new(device.clone(), queue, waits, done, over, lines).map_err(|e| Error::from_reason(e.to_string()))?;
    std::thread::Builder::new().name("gpu".into()).stack_size(16 << 20).spawn(move || work(Host { device, objects: vec![], scopes: vec![], dx12, ahead, meter, twins: Default::default() }, todo)).map_err(|e| Error::from_reason(e.to_string()))?;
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
    job(move |h| { let d: Value = serde_json::from_str(&desc).map_err(|e| Error::from_reason(e.to_string()))?; let o = describe::make(h, &kind, &d)?;
        if d["wide"] == true { if let Object::Texture(t) = &o { let t = t.clone(); h.ahead.then(move |l| { l.zeros(&t); Ok(()) })?; } }
        if let Object::Texture(t) = &o { if twins::may(&h.device, t) { let t = t.clone(); h.ahead.then(move |l| { l.cleared(&t); Ok(()) })?; } }
        h.put(id, o); Ok(())
    })
}
/// A pipeline made on a thread of its own: `{ what: "made", id, error }` once it is there
#[napi]
pub fn create_later(kind: String, id: u32, desc: String) -> Result<()> {
    let made = move |e: Option<String>| if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "made", "id": id, "error": e })); };
    now(move |h| {
        let job = match serde_json::from_str(&desc).map_err(|e| Error::from_reason(e.to_string())).and_then(|d: Value| describe::pipeline(h, &kind, &d)) { Ok(j) => j, Err(e) => { made(Some(e.reason.to_string())); return Ok(()); } };
        let device = h.device.clone();
        std::thread::Builder::new().name("pipeline".into()).stack_size(8 << 20).spawn(move || {
            let scope = device.push_error_scope(wgpu::ErrorFilter::Validation); let inner = device.push_error_scope(wgpu::ErrorFilter::Internal);
            let o = job(&device);
            let e = [pollster::block_on(inner.pop()), pollster::block_on(scope.pop())].into_iter().flatten().next().map(|e| text(&e));
            MADE.lock().unwrap().push((id, o));
            made(e);
        }).map_err(|e| Error::from_reason(e.to_string()))?;
        Ok(())
    })
}
static MADE: Mutex<Vec<(u32, Object)>> = Mutex::new(vec![]);
/// Puts the pipelines threads made in their places (before JavaScript uses one)
#[napi]
pub fn place() -> Result<()> { job(|h| { for (id, o) in std::mem::take(&mut *MADE.lock().unwrap()) { h.put(id, o); } Ok(()) }) }

#[napi]
pub fn shader(id: u32, code: String, label: String) -> Result<()> {
    job(move |h| {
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
        h.put(id, Object::Shader(Arc::new(Shader { module: m, code, checks, read: OnceLock::new() }))); Ok(())
    })
}
/// A shader module's messages, as JSON
#[napi]
pub fn shader_info(id: u32) -> Result<String> {
    asked(move |h| {
        let i = pollster::block_on(h.shader(id)?.module.get_compilation_info());
        Ok(Value::Array(i.messages.iter().map(|m| json!({ "type": format!("{:?}", m.message_type).to_lowercase(), "message": m.message, "lineNum": m.location.map_or(0, |l| l.line_number), "linePos": m.location.map_or(0, |l| l.line_position) })).collect()).to_string())
    })
}

#[napi]
pub fn buffer(id: u32, size: f64, usage: u32, mapped: bool, label: String) -> Result<()> {
    job(move |h| {
        let b = load::spent(6, || h.device.create_buffer(&wgpu::BufferDescriptor { label: Some(&label), size: size as u64, usage: describe::uses(usage), mapped_at_creation: mapped }));
        // (its bytes are known to be zeros before any are written: raw.rs)
        if usage & 11 == 8 && !mapped { let b = b.clone(); h.ahead.then(move |l| { l.made(&b); Ok(()) })?; }
        h.put(id, Object::Buffer(b)); Ok(())
    })
}
/// Maps bytes of a buffer: `{ what: "mapped", id, error }` once they are
#[napi]
pub fn map(id: u32, write: bool, offset: f64, size: f64) -> Result<()> {
    now(move |h| {
        let (a, n) = (offset as u64, size as u64); let b = h.buffer(id)?; MAPPED.lock().unwrap().insert(id, b.clone());
        let b = b.clone();
        h.ahead.then(move |l| {
            l.then(move |_| b.slice(a..a + n).map_async(if write { wgpu::MapMode::Write } else { wgpu::MapMode::Read }, move |r| {
                if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "mapped", "id": id, "error": r.err().map(|e| e.to_string()) })); }
            }));
            l.look(); Ok(())
        })
    })
}
/// The bytes of a mapped buffer from an offset on
#[napi]
pub fn read(id: u32, offset: f64, mut into: Uint8Array) -> Result<()> {
    let Some(b) = MAPPED.lock().unwrap().get(&id).cloned() else { return bad(format!("buffer {id} is not mapped")) };
    let a = offset as u64; let v = b.slice(a..a + into.len() as u64).get_mapped_range().map_err(|e| Error::from_reason(e.to_string()))?;
    // SAFETY: the array is the caller's own, new and not shared
    unsafe { into.as_mut() }.copy_from_slice(&v); Ok(())
}
/// Bytes into a mapped buffer. They are copied by the GPU's thread: the caller writes no more to them until the buffer is
/// mapped again (native.mjs: getMappedRange)
#[napi]
pub fn fill(id: u32, offset: f64, from: Uint8Array) -> Result<()> {
    if from.is_empty() { return Ok(()); }
    job(move |h| { let a = offset as u64; let mut v = h.buffer(id)?.slice(a..a + from.len() as u64).get_mapped_range_mut().map_err(|e| Error::from_reason(e.to_string()))?; v.copy_from_slice(&from); Ok(()) })
}
#[napi]
pub fn unmap(id: u32) -> Result<()> { job(move |h| { MAPPED.lock().unwrap().remove(&id); let b = h.buffer(id)?.clone(); h.ahead.then(move |_| { b.unmap(); Ok(()) }) }) }

/// A bind group: the layout's number, then five numbers a binding: its place, what it is (0 a buffer, 1 a view, 2 a
/// sampler, 3 a top level structure), the object's number, a buffer's offset, its size (0: the rest)
#[napi]
pub fn group(id: u32, layout: u32, items: Float64Array, label: String) -> Result<()> {
    let items = items.to_vec();
    job(move |h| {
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
        let layout = h.group_layout(layout)?; let g = load::spent(4, || h.device.create_bind_group(&wgpu::BindGroupDescriptor { label: Some(&label), layout, entries: &entries }));
        drop(entries); drop(tlases); h.put(id, Object::Group(g)); Ok(())
    })
}
/// A pipeline's bind group layout, as an object
#[napi]
pub fn pipeline_layout(id: u32, pipeline: u32, index: u32) -> Result<()> {
    job(move |h| {
        let l = match h.objects.get(pipeline as usize) { Some(Object::Render(p)) => p.get_bind_group_layout(index), Some(Object::Compute(p)) => p.get_bind_group_layout(index), _ => return bad("not a pipeline") };
        h.put(id, Object::GroupLayout(l)); Ok(())
    })
}

#[napi]
pub fn write_buffer(id: u32, offset: f64, from: Uint8Array) -> Result<()> { let from = from.to_vec(); job(move |h| { let b = h.buffer(id)?.clone(); h.ahead.then(move |l| { let size = from.len() as u64; load::spent(5, || l.write(vec![line::Copy { to: b, at: offset as u64, from: 0, size }], &from)); Ok(()) }) }) }
/// The same for many: four numbers each, the buffer's, where in it, where in the bytes, how many
#[napi]
pub fn write_buffers(to: Float64Array, bytes: Uint8Array) -> Result<()> {
    let (to, bytes) = (to.to_vec(), bytes.to_vec());
    job(move |h| {
        let to = to.chunks_exact(4).map(|c| Ok(line::Copy { to: h.buffer(c[0] as u32)?.clone(), at: c[1] as u64, from: c[2] as u64, size: c[3] as u64 })).collect::<Result<Vec<_>>>()?;
        h.ahead.then(move |l| { load::spent(5, || l.write(to, &bytes)); Ok(()) })
    })
}
/// texture, level, aspect (0 all, 1 stencil, 2 depth), x, y, z, offset into the bytes, bytes a row, rows an image (0: not said), width, height, layers
#[napi]
pub fn write_texture(at: Float64Array, from: Uint8Array) -> Result<()> {
    let (at, from) = (at.to_vec(), from.to_vec());
    job(move |h| {
        let t = h.texture(at[0] as u32)?.clone();
        h.ahead.then(move |l| { let n = |k: usize| at[k] as u32; l.send(None);   // (the bytes come before all that is sent next)
        l.queue.write_texture(wgpu::TexelCopyTextureInfo { texture: &t, mip_level: n(1), origin: wgpu::Origin3d { x: n(3), y: n(4), z: n(5) }, aspect: describe::aspect(n(2)) },
            &from, wgpu::TexelCopyBufferLayout { offset: at[6] as u64, bytes_per_row: Some(n(7)).filter(|x| *x != 0), rows_per_image: Some(n(8)).filter(|x| *x != 0) }, wgpu::Extent3d { width: n(9), height: n(10), depth_or_array_layers: n(11) });
        Ok(()) })
    })
}
/// The lists of commands of some encoders, each its length in words and then its words (commands.rs), run in order. soon: the
/// app waits for what they give back: they are sent at once and nothing after them with them (line.rs)
#[napi]
pub fn submit(words: Uint32Array, soon: bool) -> Result<()> {
    let words = words.to_vec();
    now(move |h| {
        let mut lists = vec![]; let mut rest: &[u32] = &words; let first = h.meter.get_mut().begin(&h.device);
        while let Some((n, w)) = rest.split_first() { let (list, more) = w.split_at(*n as usize); lists.push(h.ahead.finish(commands::encode(h, list)?, !h.scopes.is_empty())); rest = more; }
        let last = h.meter.get_mut().end(&h.device); let sent = h.meter.get_mut().sent();
        h.ahead.then(move |l| {
            l.lists(first.map(line::Encoded::is).into_iter().chain(lists).chain(last.map(line::Encoded::is)).collect()); if let Some(f) = sent { l.then(move |_| f()); } if soon { l.send(None); } Ok(())
        })
    })
}
/// `{ what: "done", id }` once the work submitted so far is. (wgpu never says so before the first submission: an empty one)
#[napi]
pub fn done(id: u32) -> Result<()> {
    now(move |h| {
        h.ahead.then(move |l| { l.some(); l.then(move |q| q.on_submitted_work_done(move || { if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "done", "id": id })); } })); l.look(); Ok(()) }) })
}

/// Lets objects go (their numbers are free again)
#[napi]
pub fn forget(ids: Uint32Array) -> Result<()> { let ids = ids.to_vec(); job(move |h| { let mut mapped = MAPPED.lock().unwrap(); for i in ids.iter() { mapped.remove(i); h.twins.borrow_mut().remove(i); if let Some(o) = h.objects.get_mut(*i as usize) { *o = Object::None; } } Ok(()) }) }
/// WebGPU's destroy() of a buffer, a texture or a query set
#[napi]
pub fn destroy(id: u32) -> Result<()> {
    job(move |h| {
        MAPPED.lock().unwrap().remove(&id); if let Some(t) = h.twins.borrow_mut().remove(&id) { h.ahead.then(move |l| { l.end(line::Ends::Texture(t)); Ok(()) })?; }
        let e = match h.objects.get(id as usize) { Some(Object::Buffer(b)) => line::Ends::Buffer(b.clone()), Some(Object::Texture(t)) => line::Ends::Texture(t.clone()), Some(Object::Queries(q)) => line::Ends::Queries(q.clone()), _ => return Ok(()) }; h.ahead.then(move |l| { l.end(e); Ok(()) })
    })
}

#[napi]
pub fn push_scope(filter: String) -> Result<()> {
    // (a scope takes what goes wrong on its own thread: one here, one on the line)
    job(move |h| { let f = match filter.as_str() { "out-of-memory" => wgpu::ErrorFilter::OutOfMemory, "internal" => wgpu::ErrorFilter::Internal, _ => wgpu::ErrorFilter::Validation }; h.scopes.push(h.device.push_error_scope(f)); h.ahead.then(move |l| { l.send(None); l.scopes.push(l.device.push_error_scope(f)); Ok(()) }) })
}
/// `{ what: "scope", id, message }`: the error the scope took, or null
#[napi]
pub fn pop_scope(id: u32) -> Result<()> {
    now(move |h| {
        let e = match h.scopes.pop() { Some(s) => pollster::block_on(s.pop()).map(|e| text(&e)), None => Some("no error scope".into()) };
        h.ahead.then(move |l| { l.send(None); let e = e.or(l.scopes.pop().and_then(|s| pollster::block_on(s.pop())).map(|e| text(&e))); if let Some(ev) = EVENTS.get() { ev.say(json!({ "what": "scope", "id": id, "message": e })); } Ok(()) })
    })
}
/// WebGPU's destroy() of the device: `{ what: "lost" }` follows once the work it has is done
#[napi]
pub fn lose() -> Result<()> { now(move |h| h.ahead.then(move |l| { l.send(None); l.device.destroy(); l.look(); Ok(()) })) }
/// How busy this thread and the GPU were so far (load.rs), as JSON
#[napi]
pub fn load() -> String { load::told().to_string() }
/// Waits until all that was asked for is done here (the process ends: a thread inside the driver would end with it)
#[napi]
pub fn finish() -> Result<()> { if JOBS.get().is_none() { return Ok(()); } let (tell, told) = mpsc::channel(); now(move |h| h.ahead.then(move |l| { l.send(None); let _ = tell.send(()); Ok(()) }))?; let _ = told.recv(); Ok(()) }
