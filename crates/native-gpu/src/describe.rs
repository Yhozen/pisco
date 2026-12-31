// SPDX-License-Identifier: GPL-2.0-or-later
//! WebGPU's descriptors, as JSON (an object in one is its number), to wgpu's. A name WebGPU has (a format, a blend
//! factor) is wgpu's own serde name.
use crate::{bad, Host, Object};
use napi::bindgen_prelude::*;
use serde::de::DeserializeOwned;
use serde_json::Value;
use std::num::NonZeroU64;

fn name<T: DeserializeOwned>(v: &Value) -> Result<T> { serde_json::from_value(v.clone()).map_err(|e| Error::from_reason(format!("{v}: {e}"))) }
fn or<T: DeserializeOwned>(v: &Value, d: T) -> Result<T> { if v.is_null() { Ok(d) } else { name(v) } }
fn maybe<T: DeserializeOwned>(v: &Value) -> Result<Option<T>> { if v.is_null() { Ok(None) } else { name(v).map(Some) } }
fn num(v: &Value, d: u32) -> u32 { v.as_f64().map_or(d, |n| n as u32) }
fn float(v: &Value, d: f32) -> f32 { v.as_f64().map_or(d, |n| n as f32) }
fn list(v: &Value) -> &[Value] { v.as_array().map_or(&[], |a| a) }
fn size(v: &Value) -> wgpu::Extent3d {
    if let Some(a) = v.as_array() { let n = |k: usize| a.get(k).map_or(1, |x| num(x, 1)); return wgpu::Extent3d { width: n(0), height: n(1), depth_or_array_layers: n(2) }; }
    wgpu::Extent3d { width: num(&v["width"], 1), height: num(&v["height"], 1), depth_or_array_layers: num(&v["depthOrArrayLayers"], 1) }
}
pub fn aspect(n: u32) -> wgpu::TextureAspect { match n { 1 => wgpu::TextureAspect::StencilOnly, 2 => wgpu::TextureAspect::DepthOnly, _ => wgpu::TextureAspect::All } }

pub fn make(h: &Host, kind: &str, d: &Value) -> Result<Object> {
    let label = d["label"].as_str(); let device = &h.device;
    Ok(match kind {
        "texture" => {
            let formats = list(&d["viewFormats"]).iter().map(name).collect::<Result<Vec<_>>>()?;
            let own = wgpu::TextureDescriptor {
                label, size: size(&d["size"]), mip_level_count: num(&d["mipLevelCount"], 1), sample_count: num(&d["sampleCount"], 1), format: name(&d["format"])?,
                dimension: match d["dimension"].as_str() { Some("1d") => wgpu::TextureDimension::D1, Some("3d") => wgpu::TextureDimension::D3, _ => wgpu::TextureDimension::D2 },
                usage: wgpu::TextureUsages::from_bits_truncate(num(&d["usage"], 0)), view_formats: &formats, texture_binding_view_dimension: None };
            // (wide: a shader has two of its words as one of 64 bits)
            if d["wide"] == true { if let Some((t, twin)) = crate::twins::wide(device, &own) { h.twins.borrow_mut().insert(num(&d["id"], 0), twin); return Ok(Object::Texture(t)); } }
            Object::Texture(device.create_texture(&own))
        }
        "view" if d["wide"] == true => {
            let all = h.twins.borrow(); let Some(t) = all.get(&num(&d["texture"], 0)) else { return bad("no words of 64 bits over this texture") };
            Object::View(t.create_view(&wgpu::TextureViewDescriptor { label, dimension: maybe(&d["dimension"])?, base_mip_level: num(&d["baseMipLevel"], 0), mip_level_count: Some(1), base_array_layer: num(&d["baseArrayLayer"], 0), array_layer_count: d["arrayLayerCount"].as_u64().map(|n| n as u32), ..Default::default() }))
        }
        // (the layers of `flat` are a volume's slices)
        "view" if d["flat"] == true => {
            let id = num(&d["texture"], 0); let t = h.texture(id)?; let mip = num(&d["baseMipLevel"], 0); let mut all = h.twins.borrow_mut();
            if !all.contains_key(&id) { all.insert(id, crate::twins::flat(device, t, &maybe(&d["format"])?.into_iter().filter(|f| *f != t.format()).collect::<Vec<_>>()).ok_or_else(|| Error::from_reason("no layers over a volume here"))?); }
            Object::Flat(all[&id].create_view(&wgpu::TextureViewDescriptor { label, format: maybe(&d["format"])?, dimension: Some(wgpu::TextureViewDimension::D2Array), base_mip_level: mip, mip_level_count: Some(1),
                base_array_layer: num(&d["baseArrayLayer"], 0), array_layer_count: d["arrayLayerCount"].as_u64().map(|n| n as u32), ..Default::default() }), t.clone(), mip)
        }
        "view" => Object::View(h.texture(num(&d["texture"], 0))?.create_view(&wgpu::TextureViewDescriptor {
            label, format: maybe(&d["format"])?, dimension: maybe(&d["dimension"])?, usage: d["usage"].as_u64().filter(|u| *u != 0).map(|u| wgpu::TextureUsages::from_bits_truncate(u as u32)),
            aspect: or(&d["aspect"], wgpu::TextureAspect::All)?, base_mip_level: num(&d["baseMipLevel"], 0), mip_level_count: d["mipLevelCount"].as_u64().map(|n| n as u32),
            base_array_layer: num(&d["baseArrayLayer"], 0), array_layer_count: d["arrayLayerCount"].as_u64().map(|n| n as u32), swizzle: swizzle(&d["swizzle"]) })),
        "sampler" => Object::Sampler(device.create_sampler(&wgpu::SamplerDescriptor {
            label, address_mode_u: or(&d["addressModeU"], Default::default())?, address_mode_v: or(&d["addressModeV"], Default::default())?, address_mode_w: or(&d["addressModeW"], Default::default())?,
            mag_filter: or(&d["magFilter"], Default::default())?, min_filter: or(&d["minFilter"], Default::default())?, mipmap_filter: or(&d["mipmapFilter"], Default::default())?,
            lod_min_clamp: float(&d["lodMinClamp"], 0.0), lod_max_clamp: float(&d["lodMaxClamp"], 32.0), compare: maybe(&d["compare"])?, anisotropy_clamp: num(&d["maxAnisotropy"], 1) as u16, border_color: None })),
        "groupLayout" => {
            let entries = list(&d["entries"]).iter().map(entry).collect::<Result<Vec<_>>>()?;
            Object::GroupLayout(device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor { label, entries: &entries }))
        }
        "layout" => {
            let groups = list(&d["bindGroupLayouts"]).iter().map(|g| if g.is_null() { Ok(None) } else { h.group_layout(num(g, 0)).map(Some) }).collect::<Result<Vec<_>>>()?;
            Object::Layout(device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor { label, bind_group_layouts: &groups, immediate_size: 0 }))
        }
        "queries" => Object::Queries(device.create_query_set(&wgpu::QuerySetDescriptor { label, ty: if d["type"] == "timestamp" { wgpu::QueryType::Timestamp } else { wgpu::QueryType::Occlusion }, count: num(&d["count"], 1) })),
        "render" | "compute" => pipeline(h, kind, d)?(device),
        // { flags, update, geometries: [{ vertexFormat, vertexCount, indexFormat, indexCount, flags }] }
        "blas" => {
            let sizes = list(&d["geometries"]).iter().map(|g| Ok(wgpu::BlasTriangleGeometrySizeDescriptor { vertex_format: name(&g["vertexFormat"])?, vertex_count: num(&g["vertexCount"], 0), index_format: maybe(&g["indexFormat"])?,
                index_count: g["indexCount"].as_u64().map(|n| n as u32), flags: wgpu::AccelerationStructureGeometryFlags::from_bits_truncate(num(&g["flags"], 0) as u8) })).collect::<Result<Vec<_>>>()?;
            Object::Blas(device.create_blas(&wgpu::CreateBlasDescriptor { label, flags: structure(&d["flags"]), update_mode: update(d) }, wgpu::BlasGeometrySizeDescriptors::Triangles { descriptors: sizes.clone() }), sizes.into())
        }
        "tlas" => Object::Tlas(std::sync::Arc::new(std::sync::Mutex::new(device.create_tlas(&wgpu::CreateTlasDescriptor { label, max_instances: num(&d["maxInstances"], 1), flags: structure(&d["flags"]), update_mode: update(d) })))),
        _ => return bad(format!("no object {kind}")),
    })
}
fn structure(v: &Value) -> wgpu::AccelerationStructureFlags { wgpu::AccelerationStructureFlags::from_bits_truncate(num(v, 0) as u8) }
fn update(d: &Value) -> wgpu::AccelerationStructureUpdateMode { if d["update"] == true { wgpu::AccelerationStructureUpdateMode::PreferUpdate } else { wgpu::AccelerationStructureUpdateMode::Build } }

// (WebGPU's bits: 1 vertex, 2 fragment, 4 compute)
fn stages(n: u32) -> wgpu::ShaderStages {
    [(1, wgpu::ShaderStages::VERTEX), (2, wgpu::ShaderStages::FRAGMENT), (4, wgpu::ShaderStages::COMPUTE)].iter().filter(|(b, _)| n & b != 0).fold(wgpu::ShaderStages::NONE, |a, (_, s)| a | *s)
}
/// A buffer's uses by WebGPU's bits, and what only this host has: 0x400, its bytes are read as a structure is built
pub fn uses(n: u32) -> wgpu::BufferUsages {
    use wgpu::BufferUsages as U;
    [U::MAP_READ, U::MAP_WRITE, U::COPY_SRC, U::COPY_DST, U::INDEX, U::VERTEX, U::UNIFORM, U::STORAGE, U::INDIRECT, U::QUERY_RESOLVE, U::BLAS_INPUT].iter().enumerate().filter(|(i, _)| n >> i & 1 != 0).fold(U::empty(), |a, (_, u)| a | *u)
}

fn entry(e: &Value) -> Result<wgpu::BindGroupLayoutEntry> {
    let (b, s, t, st) = (&e["buffer"], &e["sampler"], &e["texture"], &e["storageTexture"]); let dim = |v: &Value| or(&v["viewDimension"], wgpu::TextureViewDimension::D2);
    let ty = if b.is_object() {
        wgpu::BindingType::Buffer { ty: match b["type"].as_str() { Some("storage") => wgpu::BufferBindingType::Storage { read_only: false }, Some("read-only-storage") => wgpu::BufferBindingType::Storage { read_only: true }, _ => wgpu::BufferBindingType::Uniform },
            has_dynamic_offset: b["hasDynamicOffset"] == true, min_binding_size: NonZeroU64::new(num(&b["minBindingSize"], 0) as u64) }
    } else if s.is_object() {
        wgpu::BindingType::Sampler(match s["type"].as_str() { Some("comparison") => wgpu::SamplerBindingType::Comparison, Some("non-filtering") => wgpu::SamplerBindingType::NonFiltering, _ => wgpu::SamplerBindingType::Filtering })
    } else if t.is_object() {
        wgpu::BindingType::Texture { sample_type: match t["sampleType"].as_str() { Some("depth") => wgpu::TextureSampleType::Depth, Some("sint") => wgpu::TextureSampleType::Sint, Some("uint") => wgpu::TextureSampleType::Uint,
            Some("unfilterable-float") => wgpu::TextureSampleType::Float { filterable: false }, _ => wgpu::TextureSampleType::Float { filterable: true } }, view_dimension: dim(t)?, multisampled: t["multisampled"] == true }
    } else if st.is_object() {
        wgpu::BindingType::StorageTexture { access: or(&st["access"], wgpu::StorageTextureAccess::WriteOnly)?, format: name(&st["format"])?, view_dimension: dim(st)? }
    } else if e["accelerationStructure"].is_object() { wgpu::BindingType::AccelerationStructure { vertex_return: false } } else { return bad(format!("a binding of no kind: {e}")) };
    Ok(wgpu::BindGroupLayoutEntry { binding: num(&e["binding"], 0), visibility: stages(num(&e["visibility"], 0)), ty, count: None })
}

/// The mask of a pass into n layers at once (0: into one, the usual)
pub fn views(n: u32) -> Option<std::num::NonZeroU32> { if n == 0 { None } else { std::num::NonZeroU32::new((1 << n.min(31)) - 1) } }

/// What makes a pipeline, with all it needs taken from the host: it may run on another thread
pub fn pipeline(h: &Host, kind: &str, d: &Value) -> Result<Box<dyn FnOnce(&wgpu::Device) -> Object + Send>> {
    let label = d["label"].as_str().map(String::from); let layout = if d["layout"].is_number() { Some(h.layout(num(&d["layout"], 0))?.clone()) } else { None };
    struct Stage { module: std::sync::Arc<crate::Shader>, entry: Option<String>, constants: Vec<(String, f64)> }
    let stage = |s: &Value| -> Result<Stage> { Ok(Stage { module: h.shader(num(&s["module"], 0))?.clone(), entry: s["entryPoint"].as_str().map(String::from),
        constants: s["constants"].as_object().into_iter().flatten().map(|(k, v)| (k.clone(), v.as_f64().unwrap_or(if v == true { 1.0 } else { 0.0 }))).collect() }) };
    fn constants(s: &Stage) -> Vec<(&str, f64)> { s.constants.iter().map(|(k, v)| (k.as_str(), *v)).collect() }
    fn options<'a>(c: &'a [(&'a str, f64)]) -> wgpu::PipelineCompilationOptions<'a> { wgpu::PipelineCompilationOptions { constants: c, zero_initialize_workgroup_memory: true } }
    if kind == "compute" {
        let s = stage(&d["compute"])?;
        return Ok(Box::new(move |device| { let own = s.module.with(device, &s.constants); let c = if own.is_some() { vec![] } else { constants(&s) }; Object::Compute(device.create_compute_pipeline(&wgpu::ComputePipelineDescriptor { label: label.as_deref(), layout: layout.as_ref(), module: own.as_ref().unwrap_or(&s.module.module), entry_point: s.entry.as_deref(), compilation_options: options(&c), cache: None })) }));
    }
    let v = stage(&d["vertex"])?; let f = if d["fragment"].is_object() { Some(stage(&d["fragment"])?) } else { None };
    type Slot = Option<(u64, wgpu::VertexStepMode, Vec<wgpu::VertexAttribute>)>;
    let buffers = list(&d["vertex"]["buffers"]).iter().map(|b| -> Result<Slot> { if b.is_null() { return Ok(None); }
        Ok(Some((num(&b["arrayStride"], 0) as u64, if b["stepMode"] == "instance" { wgpu::VertexStepMode::Instance } else { wgpu::VertexStepMode::Vertex },
            list(&b["attributes"]).iter().map(|a| Ok(wgpu::VertexAttribute { format: name(&a["format"])?, offset: num(&a["offset"], 0) as u64, shader_location: num(&a["shaderLocation"], 0) })).collect::<Result<_>>()?))) }).collect::<Result<Vec<_>>>()?;
    let targets = list(&d["fragment"]["targets"]).iter().map(|t| -> Result<Option<wgpu::ColorTargetState>> { if t.is_null() { return Ok(None); }
        let part = |p: &Value| -> Result<wgpu::BlendComponent> { Ok(wgpu::BlendComponent { src_factor: or(&p["srcFactor"], wgpu::BlendFactor::One)?, dst_factor: or(&p["dstFactor"], wgpu::BlendFactor::Zero)?, operation: or(&p["operation"], wgpu::BlendOperation::Add)? }) };
        let b = &t["blend"];
        Ok(Some(wgpu::ColorTargetState { format: name(&t["format"])?, blend: if b.is_object() { Some(wgpu::BlendState { color: part(&b["color"])?, alpha: part(&b["alpha"])? }) } else { None }, write_mask: wgpu::ColorWrites::from_bits_truncate(num(&t["writeMask"], 15)) })) }).collect::<Result<Vec<_>>>()?;
    let p = &d["primitive"];
    let primitive = wgpu::PrimitiveState { topology: or(&p["topology"], wgpu::PrimitiveTopology::TriangleList)?, strip_index_format: maybe(&p["stripIndexFormat"])?, front_face: if p["frontFace"] == "cw" { wgpu::FrontFace::Cw } else { wgpu::FrontFace::Ccw },
        cull_mode: match p["cullMode"].as_str() { Some("front") => Some(wgpu::Face::Front), Some("back") => Some(wgpu::Face::Back), _ => None }, unclipped_depth: p["unclippedDepth"] == true, polygon_mode: wgpu::PolygonMode::Fill, conservative: false };
    let z = &d["depthStencil"];
    let depth_stencil = if z.is_object() {
        let face = |s: &Value| -> Result<wgpu::StencilFaceState> { Ok(wgpu::StencilFaceState { compare: or(&s["compare"], wgpu::CompareFunction::Always)?, fail_op: or(&s["failOp"], wgpu::StencilOperation::Keep)?, depth_fail_op: or(&s["depthFailOp"], wgpu::StencilOperation::Keep)?, pass_op: or(&s["passOp"], wgpu::StencilOperation::Keep)? }) };
        Some(wgpu::DepthStencilState { format: name(&z["format"])?, depth_write_enabled: z["depthWriteEnabled"].as_bool(), depth_compare: maybe(&z["depthCompare"])?,
            stencil: wgpu::StencilState { front: face(&z["stencilFront"])?, back: face(&z["stencilBack"])?, read_mask: num(&z["stencilReadMask"], !0), write_mask: num(&z["stencilWriteMask"], !0) },
            bias: wgpu::DepthBiasState { constant: z["depthBias"].as_f64().unwrap_or(0.0) as i32, slope_scale: float(&z["depthBiasSlopeScale"], 0.0), clamp: float(&z["depthBiasClamp"], 0.0) } })
    } else { None };
    let views = views(num(&d["views"], 0));
    let m = &d["multisample"]; let multisample = wgpu::MultisampleState { count: num(&m["count"], 1), mask: m["mask"].as_f64().map_or(!0, |x| x as u64), alpha_to_coverage_enabled: m["alphaToCoverageEnabled"] == true };
    Ok(Box::new(move |device| {
        let (vm, fm) = (v.module.with(device, &v.constants), f.as_ref().and_then(|f| f.module.with(device, &f.constants)));
        let (vc, fc) = (if vm.is_some() { vec![] } else { constants(&v) }, if fm.is_some() { vec![] } else { f.as_ref().map(constants).unwrap_or_default() });
        let slots: Vec<_> = buffers.iter().map(|b| b.as_ref().map(|(stride, step, a)| wgpu::VertexBufferLayout { array_stride: *stride, step_mode: *step, attributes: a })).collect();
        let layout = layout.or_else(|| { let f = f.as_ref()?; crate::auto::layout(device, v.module.read()?, v.entry.as_deref(), f.module.read()?, f.entry.as_deref()) });
        Object::Render(device.create_render_pipeline(&wgpu::RenderPipelineDescriptor { label: label.as_deref(), layout: layout.as_ref(),
            vertex: wgpu::VertexState { module: vm.as_ref().unwrap_or(&v.module.module), entry_point: v.entry.as_deref(), compilation_options: options(&vc), buffers: &slots }, primitive, depth_stencil, multisample,
            fragment: f.as_ref().map(|f| wgpu::FragmentState { module: fm.as_ref().unwrap_or(&f.module.module), entry_point: f.entry.as_deref(), compilation_options: options(&fc), targets: &targets }), multiview_mask: views, cache: None }))
    }))
}

/// A view's components as WebGPU names them: four of `r`, `g`, `b`, `a`, `0` and `1` ("rgba" where nothing is said)
fn swizzle(v: &Value) -> wgpu::TextureComponentSwizzle {
    use wgpu::ComponentSwizzle::*;
    let of = |k: usize, own| match v.as_str().and_then(|s| s.as_bytes().get(k)) { Some(b'r') => R, Some(b'g') => G, Some(b'b') => B, Some(b'a') => A, Some(b'0') => Zero, Some(b'1') => One, _ => own };
    wgpu::TextureComponentSwizzle { r: of(0, R), g: of(1, G), b: of(2, B), a: of(3, A) }
}
