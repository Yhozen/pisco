// SPDX-License-Identifier: GPL-2.0-or-later
//! Which dispatches of a compute pass wait for those before them.
//!
//! wgpu puts a barrier between any two dispatches of a pass that have the same buffer or texture to write: WebGPU has them run
//! one after the other. Direct3D 12 does so only where the app asks (a barrier of its own), and Unreal Engine has hundreds of
//! dispatches write one texture side by side: each shades other pixels, or keeps the nearest depth by an atomic. In turns, each
//! waits until the GPU has done the last one wholly.
//!
//! So a pass of an app of Direct3D 12's (free: web/gpu/backend.js dispatch) has no such barrier, and one for all of memory where
//! the app had one. What wgpu asks for because a use changed (written, then read: another layout) is kept.
//!
//! wgpu has no way to say so. Its device gets a table of Vulkan's functions in which three are these; what they do for a list
//! is told by its thread while it is finished (over).
use ash::vk;
use std::{cell::RefCell, sync::OnceLock};
use wgpu::hal::{api::Vulkan, vulkan};

/// Of a list: its dispatches by their number in it. free: from the first of a pass to behind its last one; waits: those that wait
#[derive(Default)] pub struct Order { n: u32, free: Vec<(u32, u32)>, waits: Vec<u32>, open: bool }
impl Order {
    pub fn pass(&mut self, free: bool) { self.open = free; if free { self.free.push((self.n, self.n)); self.wait(); } }
    pub fn wait(&mut self) { if self.open && self.waits.last() != Some(&self.n) { self.waits.push(self.n); } }
    pub fn dispatch(&mut self) { self.n += 1; if self.open { self.free.last_mut().unwrap().1 = self.n; } }
    /// f, which finishes the list
    pub fn over<T>(self, f: impl FnOnce() -> T) -> T {
        struct End; impl Drop for End { fn drop(&mut self) { NOW.with(|t| *t.borrow_mut() = Now::default()); } }
        NOW.with(|t| *t.borrow_mut() = Now { order: self, n: 0, pass: 0, wait: 0 }); let _end = End; f()
    }
}
#[derive(Default)] struct Now { order: Order, n: u32, pass: usize, wait: usize }
impl Now {
    // between two dispatches of a free pass
    fn within(&mut self) -> bool { while self.order.free.get(self.pass).is_some_and(|p| p.1 <= self.n) { self.pass += 1; } self.order.free.get(self.pass).is_some_and(|p| p.0 < self.n && self.n < p.1) }
    fn next(&mut self) -> bool { let w = self.order.waits.get(self.wait) == Some(&self.n); if w { self.wait += 1; } self.n += 1; w }
}
thread_local! { static NOW: RefCell<Now> = RefCell::default(); }

struct Real { barrier: vk::PFN_vkCmdPipelineBarrier, dispatch: vk::PFN_vkCmdDispatch, indirect: vk::PFN_vkCmdDispatchIndirect }
static REAL: OnceLock<Real> = OnceLock::new();
/// Whether the device is one of these
pub fn on() -> bool { REAL.get().is_some() }
fn same(from: vk::AccessFlags, to: vk::AccessFlags) -> bool { from == to && from.contains(vk::AccessFlags::SHADER_WRITE) }

unsafe extern "system" fn barrier(c: vk::CommandBuffer, from: vk::PipelineStageFlags, to: vk::PipelineStageFlags, how: vk::DependencyFlags, n: u32, all: *const vk::MemoryBarrier<'_>, bn: u32, buffers: *const vk::BufferMemoryBarrier<'_>, tn: u32, images: *const vk::ImageMemoryBarrier<'_>) {
    let real = REAL.get().unwrap().barrier;
    if n != 0 || !NOW.with(|t| t.borrow_mut().within()) { return unsafe { real(c, from, to, how, n, all, bn, buffers, tn, images) }; }
    // SAFETY: Vulkan's caller gives as many as it says
    let (b, t) = unsafe { (if bn == 0 { &[][..] } else { std::slice::from_raw_parts(buffers, bn as usize) }, if tn == 0 { &[][..] } else { std::slice::from_raw_parts(images, tn as usize) }) };
    let b: Vec<_> = b.iter().filter(|b| !same(b.src_access_mask, b.dst_access_mask)).copied().collect();
    let t: Vec<_> = t.iter().filter(|t| t.old_layout != t.new_layout || !same(t.src_access_mask, t.dst_access_mask)).copied().collect();
    if !b.is_empty() || !t.is_empty() { unsafe { real(c, from, to, how, 0, std::ptr::null(), b.len() as u32, b.as_ptr(), t.len() as u32, t.as_ptr()) } }
}
fn before(c: vk::CommandBuffer, r: &Real) {
    if !NOW.with(|t| t.borrow_mut().next()) { return; }
    let m = vk::MemoryBarrier::default().src_access_mask(vk::AccessFlags::SHADER_WRITE).dst_access_mask(vk::AccessFlags::SHADER_READ | vk::AccessFlags::SHADER_WRITE | vk::AccessFlags::INDIRECT_COMMAND_READ);
    // SAFETY: the list is wgpu's, being recorded in a compute pass
    unsafe { (r.barrier)(c, vk::PipelineStageFlags::COMPUTE_SHADER, vk::PipelineStageFlags::COMPUTE_SHADER | vk::PipelineStageFlags::DRAW_INDIRECT, vk::DependencyFlags::empty(), 1, &m, 0, std::ptr::null(), 0, std::ptr::null()) };
}
unsafe extern "system" fn dispatch(c: vk::CommandBuffer, x: u32, y: u32, z: u32) { let r = REAL.get().unwrap(); before(c, r); unsafe { (r.dispatch)(c, x, y, z) } }
unsafe extern "system" fn indirect(c: vk::CommandBuffer, b: vk::Buffer, at: vk::DeviceSize) { let r = REAL.get().unwrap(); before(c, r); unsafe { (r.indirect)(c, b, at) } }

/// The adapter's device with that table (None: not on Vulkan, or it can not be had so: wgpu's own then)
pub fn device(a: &wgpu::Adapter, d: &wgpu::DeviceDescriptor<'_>) -> Option<(wgpu::Device, wgpu::Queue)> {
    // SAFETY: what wgpu-hal's own open_with_callback does, of the same version, but for the table; the device is wgpu's then
    unsafe {
        let open = {
            let own = a.as_hal::<Vulkan>()?; let own: &vulkan::Adapter = &own;
            let names = own.required_device_extensions(d.required_features); let mut can = own.physical_device_features(&names, d.required_features);
            let queues = [vk::DeviceQueueCreateInfo::default().queue_family_index(0).queue_priorities(&[1.0])]; let at: Vec<_> = names.iter().map(|n| n.as_ptr()).collect();
            let info = can.add_to_device_create(vk::DeviceCreateInfo::default().queue_create_infos(&queues).enabled_extension_names(&at));
            let raw = own.shared_instance().raw_instance().create_device(own.raw_physical_device(), &info, None).ok()?;
            let mut f = raw.fp_v1_0().clone();
            let _ = REAL.set(Real { barrier: f.cmd_pipeline_barrier, dispatch: f.cmd_dispatch, indirect: f.cmd_dispatch_indirect });
            (f.cmd_pipeline_barrier, f.cmd_dispatch, f.cmd_dispatch_indirect) = (barrier, dispatch, indirect);
            let raw = ash::Device::from_parts_1_3(raw.handle(), f, raw.fp_v1_1().clone(), raw.fp_v1_2().clone(), raw.fp_v1_3().clone());
            own.device_from_raw(raw, None, &names, d.required_features, &d.required_limits, &d.memory_hints, 0, 0).ok()?
        };
        a.create_device_from_hal::<Vulkan>(open, d).ok()
    }
}
