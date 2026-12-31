// SPDX-License-Identifier: GPL-2.0-or-later
//! A second texture of wgpu's over the same image, for what wgpu has no view of:
//! - a volume's slices as the layers of a texture. A pass into many layers at once (multiview) takes a view of a texture with
//!   layers, and a volume has none in WebGPU (flat);
//! - two words of 32 bits as one of 64, for atomics (Direct3D 12 has them on R32G32_UINT, Vulkan on R64_UINT: wide).
//!
//! The second is only ever used in one way, so wgpu has it as that from the start and never changes its layout. The first is
//! brought to that before each such pass (transition), and from it by whatever comes next.
use std::collections::HashMap;
use wgpu::hal::{self, api::Vulkan};

/// (by the first one's number)
pub type Twins = std::cell::RefCell<HashMap<u32, wgpu::Texture>>;
pub fn can(info: &wgpu::AdapterInfo, f: wgpu::Features) -> bool { info.backend == wgpu::Backend::Vulkan && f.contains(wgpu::Features::MULTIVIEW | wgpu::Features::CLEAR_TEXTURE) }
/// Whether a volume may be drawn into so: it is cleared as it is made then (Line::cleared), as wgpu does not learn that it is written
pub fn may(d: &wgpu::Device, t: &wgpu::Texture) -> bool { t.dimension() == wgpu::TextureDimension::D3 && t.usage().contains(wgpu::TextureUsages::RENDER_ATTACHMENT) && can(&d.adapter_info(), d.features()) }

/// The texture of layers over a volume
pub fn flat(device: &wgpu::Device, t: &wgpu::Texture, formats: &[wgpu::TextureFormat]) -> Option<wgpu::Texture> {
    let size = wgpu::Extent3d { width: t.width(), height: t.height(), depth_or_array_layers: t.depth_or_array_layers() };
    // SAFETY: the image is the volume's, made to be seen as layers (wgpu-hal's TYPE_2D_ARRAY_COMPATIBLE for a volume that is a target);
    // it outlives this one, which is destroyed before it (lib.rs, destroy)
    unsafe {
        let raw = t.as_hal::<Vulkan>()?.raw_handle();
        let own = device.as_hal::<Vulkan>()?.texture_from_raw(raw, &hal::TextureDescriptor { label: None, size, mip_level_count: t.mip_level_count(), sample_count: 1, dimension: wgpu::TextureDimension::D2, format: t.format(),
            usage: wgpu::TextureUses::COLOR_TARGET, memory_flags: hal::MemoryFlags::empty(), texture_binding_view_dimension: None, view_formats: formats.to_vec() }, Some(Box::new(|| {})), hal::vulkan::TextureMemory::External);
        Some(device.create_texture_from_hal::<Vulkan>(own, &wgpu::TextureDescriptor { label: Some("a volume's slices"), size, mip_level_count: t.mip_level_count(), sample_count: 1, dimension: wgpu::TextureDimension::D2, format: t.format(),
            usage: wgpu::TextureUsages::RENDER_ATTACHMENT, view_formats: formats, texture_binding_view_dimension: None }, wgpu::TextureUses::COLOR_TARGET, true))
    }
}
/// A texture of two words of 32 bits, and the one of 64 over it. Its image is made by wgpu-hal, which takes both formats; wgpu would not
pub fn wide(device: &wgpu::Device, d: &wgpu::TextureDescriptor) -> Option<(wgpu::Texture, wgpu::Texture)> {
    use wgpu::{hal::Device, TextureFormat::R64Uint, TextureUses as Uses};
    let all = Uses::RESOURCE | Uses::COPY_SRC | Uses::COPY_DST | Uses::STORAGE_READ_ONLY | Uses::STORAGE_WRITE_ONLY | Uses::STORAGE_READ_WRITE | Uses::STORAGE_ATOMIC;
    let draws = if d.usage.contains(wgpu::TextureUsages::RENDER_ATTACHMENT) { Uses::COLOR_TARGET } else { Uses::empty() };
    let of = |format, usage, view_formats| hal::TextureDescriptor { label: None, size: d.size, mip_level_count: d.mip_level_count, sample_count: 1, dimension: d.dimension, format, usage, memory_flags: hal::MemoryFlags::empty(), texture_binding_view_dimension: None, view_formats };
    // SAFETY: both are of one image of the device's, made for both formats; the second is destroyed first (lib.rs, destroy). It has
    // zeros before anything reads it (Line::zeros)
    unsafe {
        let own = device.as_hal::<Vulkan>()?; let image = own.create_texture(&of(d.format, all | draws, vec![d.format, R64Uint])).ok()?;
        let twin = own.texture_from_raw(image.raw_handle(), &of(R64Uint, Uses::STORAGE_ATOMIC, vec![]), Some(Box::new(|| {})), hal::vulkan::TextureMemory::External); drop(own);
        let first = device.create_texture_from_hal::<Vulkan>(image, d, Uses::UNINITIALIZED, true);
        Some((first, device.create_texture_from_hal::<Vulkan>(twin, &wgpu::TextureDescriptor { label: Some("words of 64 bits"), format: R64Uint, usage: wgpu::TextureUsages::STORAGE_BINDING | wgpu::TextureUsages::STORAGE_ATOMIC, view_formats: &[], ..d.clone() }, Uses::STORAGE_ATOMIC, true)))
    }
}
/// These, all of them, as shaders with atomics have them
pub fn stored<'a>(e: &mut wgpu::CommandEncoder, all: impl Iterator<Item = &'a wgpu::Texture>) {
    e.transition_resources(std::iter::empty(), all.map(|texture| wgpu::TextureTransition { texture, selector: None, state: wgpu::TextureUses::STORAGE_READ_WRITE }));
}
/// The volumes of these views as targets, before a pass into them
pub fn transition<'a>(e: &mut wgpu::CommandEncoder, volumes: impl Iterator<Item = (&'a wgpu::Texture, u32)>) {
    e.transition_resources(std::iter::empty(), volumes.map(|(texture, mip)| wgpu::TextureTransition { texture, selector: Some(wgpu::wgt::TextureSelector { mips: mip..mip + 1, layers: 0..1 }), state: wgpu::TextureUses::COLOR_TARGET }));
}
