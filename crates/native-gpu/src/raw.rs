// SPDX-License-Identifier: GPL-2.0-or-later
//! Copies given to Vulkan itself. wgpu makes a command of each copy, and between two into the same buffer a barrier, for which
//! the GPU waits until the first is through. An Unreal Engine frame writes 1,100 pieces of a few dozen buffers: here they
//! are a command for each buffer, and none waits.
//!
//! wgpu wants to know what its resources are used for: a list of its own before these brings them into the state they are
//! copied in (transition_resources), and holds them until the GPU is done. That what is written here is no longer
//! uninitialized memory, which wgpu clears at its first use, it does not learn: a buffer is cleared once when it is made (Line::made).
use ash::vk;
use std::collections::{BTreeMap, HashMap};
use wgpu::hal::api::Vulkan;

/// Bytes of one buffer into another
pub struct Region { pub from: wgpu::Buffer, pub start: u64, pub to: wgpu::Buffer, pub at: u64, pub size: u64 }
pub struct Raw { device: ash::Device }
impl Raw {
    /// None: the device is not Vulkan's
    pub fn of(device: &wgpu::Device) -> Option<Self> { Some(Raw { device: unsafe { device.as_hal::<Vulkan>() }?.raw_device().clone() }) }
    /// The lists that do these copies in their order: a region written twice has the later bytes
    pub fn copies(&self, device: &wgpu::Device, regions: &[Region], mut before: wgpu::CommandEncoder) -> [wgpu::CommandEncoder; 2] {
        let mut used: HashMap<&wgpu::Buffer, wgpu::BufferUses> = HashMap::new();
        for r in regions { used.insert(&r.from, wgpu::BufferUses::COPY_SRC); used.insert(&r.to, wgpu::BufferUses::COPY_DST); }
        before.transition_resources(used.into_iter().map(|(buffer, state)| wgpu::BufferTransition { buffer, state }), std::iter::empty());
        let mut e = device.create_command_encoder(&Default::default());
        // SAFETY: the buffers are this device's, are held by `before` and in the state it brought them to; the regions are inside of them (Line::write)
        unsafe { e.as_hal_mut::<Vulkan, _, _>(|e| if let Some(e) = e { self.record(e.raw_handle(), regions) }) };
        [before, e]
    }
    /// The lists that fill a colour texture with zeros
    pub fn zeros(&self, device: &wgpu::Device, texture: &wgpu::Texture) -> [wgpu::CommandEncoder; 2] {
        let mut before = device.create_command_encoder(&Default::default());
        before.transition_resources(std::iter::empty(), std::iter::once(wgpu::TextureTransition { texture, selector: None, state: wgpu::TextureUses::COPY_DST }));
        let mut e = device.create_command_encoder(&Default::default());
        let all = [vk::ImageSubresourceRange::default().aspect_mask(vk::ImageAspectFlags::COLOR).level_count(vk::REMAINING_MIP_LEVELS).layer_count(vk::REMAINING_ARRAY_LAYERS)];
        // SAFETY: the image is this device's, is held by `before` and in the layout it brought it to
        unsafe { e.as_hal_mut::<Vulkan, _, _>(|e| if let (Some(e), Some(t)) = (e, texture.as_hal::<Vulkan>()) { self.device.cmd_clear_color_image(e.raw_handle(), t.raw_handle(), vk::ImageLayout::TRANSFER_DST_OPTIMAL, &vk::ClearColorValue::default(), &all) }) };
        [before, e]
    }
    unsafe fn record(&self, list: vk::CommandBuffer, regions: &[Region]) {
        let raw = |b: &wgpu::Buffer| unsafe { b.as_hal::<Vulkan>().map(|b| b.raw_handle()) };
        // (each buffer's regions, and what of it they write: from, to)
        let mut all: HashMap<(vk::Buffer, vk::Buffer), Vec<vk::BufferCopy>> = HashMap::new(); let mut written: HashMap<vk::Buffer, BTreeMap<u64, u64>> = HashMap::new();
        let send = |all: &mut HashMap<(vk::Buffer, vk::Buffer), Vec<vk::BufferCopy>>| for ((from, to), l) in all.drain() { unsafe { self.device.cmd_copy_buffer(list, from, to, &l) } };
        for r in regions {
            let (Some(from), Some(to)) = (raw(&r.from), raw(&r.to)) else { continue }; let end = r.at + r.size;
            if written.get(&to).is_some_and(|w| w.range(..end).next_back().is_some_and(|(_, e)| *e > r.at)) {
                send(&mut all); written.clear();
                let b = [vk::MemoryBarrier::default().src_access_mask(vk::AccessFlags::TRANSFER_WRITE).dst_access_mask(vk::AccessFlags::TRANSFER_WRITE)];
                unsafe { self.device.cmd_pipeline_barrier(list, vk::PipelineStageFlags::TRANSFER, vk::PipelineStageFlags::TRANSFER, vk::DependencyFlags::empty(), &b, &[], &[]) };
            }
            written.entry(to).or_default().insert(r.at, end);
            all.entry((from, to)).or_default().push(vk::BufferCopy { src_offset: r.start, dst_offset: r.at, size: r.size });
        }
        send(&mut all);
    }
}
