// SPDX-License-Identifier: GPL-2.0-or-later
//! A volume's slices as the layers of a texture. A pass into many layers at once (multiview) takes a view of a texture
//! with layers, and WebGPU has none of a volume: Vulkan has. So a second texture of wgpu's is over the same image, which
//! wgpu takes for one of layers. It is only ever a target, so wgpu has it as that from the start and never changes its layout;
//! the volume itself is brought to that before each such pass (transition), and from it by what comes next.
use std::collections::HashMap;
use wgpu::hal::{self, api::Vulkan};

/// (by the volume's number)
pub type Flats = std::cell::RefCell<HashMap<u32, wgpu::Texture>>;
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
/// The volumes of these views as targets, before a pass into them
pub fn transition<'a>(e: &mut wgpu::CommandEncoder, volumes: impl Iterator<Item = (&'a wgpu::Texture, u32)>) {
    e.transition_resources(std::iter::empty(), volumes.map(|(texture, mip)| wgpu::TextureTransition { texture, selector: Some(wgpu::wgt::TextureSelector { mips: mip..mip + 1, layers: 0..1 }), state: wgpu::TextureUses::COLOR_TARGET }));
}
