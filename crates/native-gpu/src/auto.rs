// SPDX-License-Identifier: GPL-2.0-or-later
//! WebGPU's default pipeline layout ("auto") where wgpu's own does not follow the specification: wgpu refuses a buffer
//! that two stages declare with different sizes, and a texture only one of them samples. The specification takes the
//! larger size, and a texture that is filtered when either stage samples it. Made only when two stages differ so.
use std::collections::BTreeMap;
use std::num::NonZeroU64;
use wgpu::naga::{self, valid::ModuleInfo, AddressSpace, ImageClass, ImageDimension, ScalarKind, ShaderStage, StorageAccess, TypeInner};

pub type Read = (naga::Module, ModuleInfo);
pub fn read(code: &str) -> Option<Read> {
    let m = naga::front::wgsl::parse_str(code).ok()?;
    let i = naga::valid::Validator::new(naga::valid::ValidationFlags::all(), naga::valid::Capabilities::all()).validate(&m).ok()?;
    Some((m, i))
}
type Bindings = BTreeMap<(u32, u32), wgpu::BindingType>;

fn kind(m: &naga::Module, v: &naga::GlobalVariable, sampled: bool) -> Option<wgpu::BindingType> {
    let inner = &m.types[v.ty].inner;
    Some(match (v.space, inner) {
        (AddressSpace::Uniform, _) => wgpu::BindingType::Buffer { ty: wgpu::BufferBindingType::Uniform, has_dynamic_offset: false, min_binding_size: NonZeroU64::new(inner.size(m.to_ctx()) as u64) },
        (AddressSpace::Storage { access }, _) => wgpu::BindingType::Buffer { ty: wgpu::BufferBindingType::Storage { read_only: access == StorageAccess::LOAD }, has_dynamic_offset: false, min_binding_size: NonZeroU64::new(inner.size(m.to_ctx()) as u64) },
        (_, TypeInner::Sampler { comparison }) => wgpu::BindingType::Sampler(if *comparison { wgpu::SamplerBindingType::Comparison } else { wgpu::SamplerBindingType::Filtering }),
        (_, TypeInner::AccelerationStructure { vertex_return }) => wgpu::BindingType::AccelerationStructure { vertex_return: *vertex_return },
        (_, TypeInner::Image { dim, arrayed, class }) => {
            use wgpu::TextureViewDimension as D;
            let view_dimension = match (dim, arrayed) { (ImageDimension::D1, _) => D::D1, (ImageDimension::D2, true) => D::D2Array, (ImageDimension::D2, _) => D::D2, (ImageDimension::D3, _) => D::D3, (ImageDimension::Cube, true) => D::CubeArray, (ImageDimension::Cube, _) => D::Cube };
            match class {
                ImageClass::Sampled { kind, multi } => wgpu::BindingType::Texture { view_dimension, multisampled: *multi, sample_type: match kind { ScalarKind::Sint => wgpu::TextureSampleType::Sint, ScalarKind::Uint => wgpu::TextureSampleType::Uint, _ => wgpu::TextureSampleType::Float { filterable: sampled } } },
                ImageClass::Depth { multi } => wgpu::BindingType::Texture { view_dimension, multisampled: *multi, sample_type: wgpu::TextureSampleType::Depth },
                // (a storage format's name in WebGPU is naga's in small letters)
                ImageClass::Storage { format, access } => wgpu::BindingType::StorageTexture { view_dimension, format: serde_json::from_value(serde_json::Value::String(format!("{format:?}").to_lowercase())).ok()?,
                    access: if *access == StorageAccess::LOAD { wgpu::StorageTextureAccess::ReadOnly } else if *access == StorageAccess::STORE { wgpu::StorageTextureAccess::WriteOnly } else { wgpu::StorageTextureAccess::ReadWrite } },
                _ => return None,
            }
        }
        _ => return None,
    })
}
fn bindings(r: &Read, stage: ShaderStage, entry: Option<&str>) -> Option<Bindings> {
    let (m, info) = r; let k = m.entry_points.iter().position(|e| e.stage == stage && entry.is_none_or(|n| n == e.name))?; let used = info.get_entry_point(k);
    let sampled: Vec<_> = used.sampling_set.iter().map(|s| s.image).collect(); let mut all = Bindings::new();
    for (h, v) in m.global_variables.iter() {
        let Some(b) = &v.binding else { continue }; if used[h].is_empty() { continue; }
        all.insert((b.group, b.binding), kind(m, v, sampled.contains(&h))?);
    }
    Some(all)
}

/// The layout of a pipeline of these two stages, when wgpu's own way would refuse it for how the stages differ
pub fn layout(device: &wgpu::Device, v: &Read, ve: Option<&str>, f: &Read, fe: Option<&str>) -> Option<wgpu::PipelineLayout> {
    let (a, b) = (bindings(v, ShaderStage::Vertex, ve)?, bindings(f, ShaderStage::Fragment, fe)?);
    let mut all: BTreeMap<(u32, u32), (wgpu::BindingType, wgpu::ShaderStages)> = a.into_iter().map(|(k, t)| (k, (t, wgpu::ShaderStages::VERTEX))).collect(); let mut differ = false;
    for (k, t) in b {
        let Some((had, stages)) = all.get_mut(&k) else { all.insert(k, (t, wgpu::ShaderStages::FRAGMENT)); continue };
        *stages |= wgpu::ShaderStages::FRAGMENT; if *had == t { continue; } differ = true;
        match (had, t) {
            (wgpu::BindingType::Buffer { ty: x, min_binding_size: n, .. }, wgpu::BindingType::Buffer { ty: y, min_binding_size: o, .. }) if *x == y => *n = (*n).max(o),
            (wgpu::BindingType::Texture { sample_type: wgpu::TextureSampleType::Float { filterable }, view_dimension: x, multisampled: p }, wgpu::BindingType::Texture { sample_type: wgpu::TextureSampleType::Float { filterable: g }, view_dimension: y, multisampled: q }) if *x == y && *p == q => *filterable |= g,
            _ => return None,   // (not to be joined: wgpu says why)
        }
    }
    if !differ { return None; }
    let last = all.keys().map(|k| k.0).max()?;
    let groups: Vec<_> = (0..=last).map(|g| device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor { label: None, entries: &all.range((g, 0)..=(g, u32::MAX)).map(|(k, (ty, visibility))| wgpu::BindGroupLayoutEntry { binding: k.1, visibility: *visibility, ty: *ty, count: None }).collect::<Vec<_>>() })).collect();
    Some(device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor { label: None, bind_group_layouts: &groups.iter().map(Some).collect::<Vec<_>>(), immediate_size: 0 }))
}
