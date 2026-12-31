// SPDX-License-Identifier: GPL-2.0-or-later
//! A command encoder's list of words, run into wgpu's (web/gpu/native.mjs writes it, with the same numbers): a word that
//! says what (OP), then its operands. A 64-bit number is two words, the low one first; a float is its bits; an object
//! is its number.
use crate::{bad, describe::aspect, Host, Object};
use napi::bindgen_prelude::*;

struct Words<'a> { w: &'a [u32], at: usize }
impl<'a> Words<'a> {
    fn u(&mut self) -> Result<u32> { let v = self.w.get(self.at).copied(); self.at += 1; v.ok_or_else(|| Error::from_reason("a list of commands ends inside one")) }
    fn i(&mut self) -> Result<i32> { Ok(self.u()? as i32) }
    fn f(&mut self) -> Result<f32> { Ok(f32::from_bits(self.u()?)) }
    fn d(&mut self) -> Result<f64> { let (a, b) = (self.u()? as u64, self.u()? as u64); Ok(f64::from_bits(a | b << 32)) }
    fn l(&mut self) -> Result<u64> { let (a, b) = (self.u()? as u64, self.u()? as u64); Ok(a | b << 32) }
    fn some(&mut self, n: usize) -> Result<&'a [u32]> { let s = self.w.get(self.at..self.at + n); self.at += n; s.ok_or_else(|| Error::from_reason("a list of commands ends inside one")) }
    fn next(&mut self) -> Option<u32> { let v = self.w.get(self.at).copied(); self.at += 1; v }
}
fn texture<'a>(h: &'a Host, w: &mut Words) -> Result<wgpu::TexelCopyTextureInfo<'a>> {
    Ok(wgpu::TexelCopyTextureInfo { texture: h.texture(w.u()?)?, mip_level: w.u()?, aspect: aspect(w.u()?), origin: wgpu::Origin3d { x: w.u()?, y: w.u()?, z: w.u()? } })
}
fn buffer<'a>(h: &'a Host, w: &mut Words) -> Result<wgpu::TexelCopyBufferInfo<'a>> {
    Ok(wgpu::TexelCopyBufferInfo { buffer: h.buffer(w.u()?)?, layout: wgpu::TexelCopyBufferLayout { offset: w.l()?, bytes_per_row: Some(w.u()?).filter(|n| *n != 0), rows_per_image: Some(w.u()?).filter(|n| *n != 0) } })
}
fn extent(w: &mut Words) -> Result<wgpu::Extent3d> { Ok(wgpu::Extent3d { width: w.u()?, height: w.u()?, depth_or_array_layers: w.u()? }) }
fn store(n: u32) -> wgpu::StoreOp { if n == 1 { wgpu::StoreOp::Store } else { wgpu::StoreOp::Discard } }
fn slice(b: &wgpu::Buffer, at: u64, n: u64) -> wgpu::BufferSlice<'_> { if n == 0 { b.slice(at..) } else { b.slice(at..at + n) } }

pub fn encode(h: &Host, list: &[u32]) -> Result<(wgpu::CommandEncoder, crate::order::Order)> {
    let w = &mut Words { w: list, at: 0 };
    let (mut e, mut order) = (h.device.create_command_encoder(&Default::default()), crate::order::Order::default());
    while let Some(op) = w.next() {
        match op {
            1 => { let (s, a, d, b, n) = (w.u()?, w.l()?, w.u()?, w.l()?, w.l()?); e.copy_buffer_to_buffer(h.buffer(s)?, a, h.buffer(d)?, b, n); }
            2 => { let (s, d) = (buffer(h, w)?, texture(h, w)?); e.copy_buffer_to_texture(s, d, extent(w)?); }
            3 => { let (s, d) = (texture(h, w)?, buffer(h, w)?); e.copy_texture_to_buffer(s, d, extent(w)?); }
            4 => { let (s, d) = (texture(h, w)?, texture(h, w)?); e.copy_texture_to_texture(s, d, extent(w)?); }
            5 => { let (b, a, n) = (w.u()?, w.l()?, w.l()?); e.clear_buffer(h.buffer(b)?, a, Some(n).filter(|n| *n != 0)); }
            6 => { let (q, a, n, b, o) = (w.u()?, w.u()?, w.u()?, w.u()?, w.l()?); e.resolve_query_set(h.queries(q)?, a..a + n, h.buffer(b)?, o); }
            7 => render(h, w, &mut e)?,
            8 => compute(h, w, &mut e, &mut order)?,
            9 => build(h, w, &mut e)?,
            10 => { let mut all = vec![]; for _ in 0..w.u()? { all.push(h.texture(w.u()?)?); } crate::twins::stored(&mut e, all.into_iter()); }
            _ => return bad(format!("no command {op}")),
        }
    }
    Ok((e, order))
}

fn render(h: &Host, w: &mut Words, e: &mut wgpu::CommandEncoder) -> Result<()> {
    let n = w.u()?; let mut colors = Vec::with_capacity(n as usize); let mut volumes = vec![];
    for _ in 0..n {
        let (v, slice, resolve, load, st) = (w.u()?, w.u()?, w.u()?, w.u()?, w.u()?); let c = wgpu::Color { r: w.d()?, g: w.d()?, b: w.d()?, a: w.d()? };
        if let Some(Object::Flat(_, t, mip)) = h.objects.get(v as usize) { volumes.push((t, *mip)); }
        colors.push(if v == 0 { None } else { Some(wgpu::RenderPassColorAttachment { view: h.view(v)?, depth_slice: Some(slice).filter(|s| *s != !0), resolve_target: if resolve != 0 { Some(h.view(resolve)?) } else { None },
            ops: wgpu::Operations { load: if load == 1 { wgpu::LoadOp::Load } else { wgpu::LoadOp::Clear(c) }, store: store(st) } }) });
    }
    // (a view, or 0; then how the depth and the stencil are loaded: 0 not said (they are only read), 1 kept, 2 cleared)
    let z = w.u()?; let (dl, ds, dc, sl, ss, sc) = (w.u()?, w.u()?, w.f()?, w.u()?, w.u()?, w.u()?);
    let depth = if z == 0 { None } else { Some(wgpu::RenderPassDepthStencilAttachment { view: h.view(z)?,
        depth_ops: if dl == 0 { None } else { Some(wgpu::Operations { load: if dl == 1 { wgpu::LoadOp::Load } else { wgpu::LoadOp::Clear(dc) }, store: store(ds) }) },
        stencil_ops: if sl == 0 { None } else { Some(wgpu::Operations { load: if sl == 1 { wgpu::LoadOp::Load } else { wgpu::LoadOp::Clear(sc) }, store: store(ss) }) } }) };
    let (occlusion, times, first, last) = (w.u()?, w.u()?, w.u()?, w.u()?); let views = w.u()?;
    if !volumes.is_empty() { crate::twins::transition(e, volumes.into_iter()); }
    let mut p = e.begin_render_pass(&wgpu::RenderPassDescriptor { label: None, color_attachments: &colors, depth_stencil_attachment: depth,
        occlusion_query_set: if occlusion != 0 { Some(h.queries(occlusion)?) } else { None }, multiview_mask: crate::describe::views(views),
        timestamp_writes: if times != 0 { Some(wgpu::RenderPassTimestampWrites { query_set: h.queries(times)?, beginning_of_pass_write_index: Some(first).filter(|x| *x != !0), end_of_pass_write_index: Some(last).filter(|x| *x != !0) }) } else { None } });
    loop {
        match w.u()? {
            20 => { if views == 0 { if let Some((s, i)) = h.meter.borrow_mut().mark(crate::load::BETWEEN, 2) { p.write_timestamp(s, i); } } return Ok(()) }
            21 => { let id = w.u()?; if views == 0 { if let Some((s, i)) = h.meter.borrow_mut().mark(id, 2) { p.write_timestamp(s, i); } } p.set_pipeline(h.render(id)?) }
            22 => { let (i, g, n) = (w.u()?, w.u()?, w.u()?); let o = w.some(n as usize)?; if g == 0 { p.set_bind_group(i, None, o) } else { p.set_bind_group(i, h.group(g)?, o) } }
            23 => { let (s, b, a, n) = (w.u()?, w.u()?, w.l()?, w.l()?); if b == 0 { p.set_vertex_buffer(s, None) } else { p.set_vertex_buffer(s, slice(h.buffer(b)?, a, n)) } }
            24 => { let (b, wide, a, n) = (w.u()?, w.u()?, w.l()?, w.l()?); p.set_index_buffer(slice(h.buffer(b)?, a, n), if wide != 0 { wgpu::IndexFormat::Uint32 } else { wgpu::IndexFormat::Uint16 }); }
            25 => p.set_viewport(w.f()?, w.f()?, w.f()?, w.f()?, w.f()?, w.f()?),
            26 => p.set_scissor_rect(w.u()?, w.u()?, w.u()?, w.u()?),
            27 => p.set_blend_constant(wgpu::Color { r: w.d()?, g: w.d()?, b: w.d()?, a: w.d()? }),
            28 => p.set_stencil_reference(w.u()?),
            29 => { let (n, i, a, b) = (w.u()?, w.u()?, w.u()?, w.u()?); p.draw(a..a.wrapping_add(n), b..b.wrapping_add(i)); }
            30 => { let (n, i, a, v, b) = (w.u()?, w.u()?, w.u()?, w.i()?, w.u()?); p.draw_indexed(a..a.wrapping_add(n), v, b..b.wrapping_add(i)); }
            31 => { let (b, a) = (w.u()?, w.l()?); p.draw_indirect(h.buffer(b)?, a); }
            32 => { let (b, a) = (w.u()?, w.l()?); p.draw_indexed_indirect(h.buffer(b)?, a); }
            33 => p.begin_occlusion_query(w.u()?),
            34 => p.end_occlusion_query(),
            op => return bad(format!("no command {op} in a render pass")),
        }
    }
}

fn compute(h: &Host, w: &mut Words, e: &mut wgpu::CommandEncoder, order: &mut crate::order::Order) -> Result<()> {
    order.pass(w.u()? != 0); let (times, first, last) = (w.u()?, w.u()?, w.u()?);
    let mut p = e.begin_compute_pass(&wgpu::ComputePassDescriptor { label: None,
        timestamp_writes: if times != 0 { Some(wgpu::ComputePassTimestampWrites { query_set: h.queries(times)?, beginning_of_pass_write_index: Some(first).filter(|x| *x != !0), end_of_pass_write_index: Some(last).filter(|x| *x != !0) }) } else { None } });
    loop {
        match w.u()? {
            20 => { if let Some((s, i)) = h.meter.borrow_mut().mark(crate::load::BETWEEN, 2) { p.write_timestamp(s, i); } return Ok(()) }
            21 => { let id = w.u()?; if let Some((s, i)) = h.meter.borrow_mut().mark(id, 2) { p.write_timestamp(s, i); } p.set_pipeline(h.compute(id)?) }
            22 => { let (i, g, n) = (w.u()?, w.u()?, w.u()?); let o = w.some(n as usize)?; if g == 0 { p.set_bind_group(i, None, o) } else { p.set_bind_group(i, h.group(g)?, o) } }
            35 => { order.dispatch(); p.dispatch_workgroups(w.u()?, w.u()?, w.u()?) }
            37 => order.wait(),
            36 => { order.dispatch(); let (b, a) = (w.u()?, w.l()?); p.dispatch_workgroups_indirect(h.buffer(b)?, a); }
            op => return bad(format!("no command {op} in a compute pass")),
        }
    }
}

/// Acceleration structures built: how many bottom level ones, each its number, how many geometries, and for each
/// geometry its vertices (buffer, first, bytes a vertex) and its indices (buffer or 0, first) and its transform (buffer or
/// 0, offset); then how many top level ones, each its number, how many instances, and for each its bottom level structure
/// (0: none), its number for shaders, its mask, its record's offset, its flags, and its 3x4 transform by rows
fn build(h: &Host, w: &mut Words, e: &mut wgpu::CommandEncoder) -> Result<()> {
    let blas = |id: u32| match h.objects.get(id as usize) { Some(Object::Blas(b, s)) => Ok((b, s)), _ => bad(format!("object {id} is not a bottom level structure")) };
    let mut bottoms = vec![];
    for _ in 0..w.u()? {
        let (b, sizes) = blas(w.u()?)?; let n = w.u()? as usize; let mut g = vec![];
        if n > sizes.len() { return bad("a structure built from more geometries than it was made for"); }
        for size in sizes.iter().take(n) {
            let (v, first, stride, i, from, t, at) = (w.u()?, w.u()?, w.u()?, w.u()?, w.u()?, w.u()?, w.l()?);
            g.push(wgpu::BlasTriangleGeometry { size, vertex_buffer: h.buffer(v)?, first_vertex: first, vertex_stride: stride as u64, index_buffer: if i != 0 { Some(h.buffer(i)?) } else { None }, first_index: if i != 0 { Some(from) } else { None },
                transform_buffer: if t != 0 { Some(h.buffer(t)?) } else { None }, transform_buffer_offset: if t != 0 { Some(at) } else { None } });
        }
        bottoms.push(wgpu::BlasBuildEntry { blas: b, geometry: wgpu::BlasGeometries::TriangleGeometries(g) });
    }
    let mut tops = vec![];
    for _ in 0..w.u()? {
        let mut t = h.tlas(w.u()?)?.lock().unwrap(); let n = w.u()? as usize; let all = t.get().len();
        if n > all { return bad(format!("{n} instances in a structure made for {all}")); }
        for k in 0..n {
            let (b, custom, mask, record, flags) = (w.u()?, w.u()?, w.u()?, w.u()?, w.u()?); let m = w.some(12)?;
            t[k] = if b == 0 { None } else { let mut x = [0f32; 12]; for (a, b) in x.iter_mut().zip(m) { *a = f32::from_bits(*b); }
                Some(wgpu::TlasInstance::new(blas(b)?.0, x, custom, mask as u8, record, wgpu::AccelerationStructureInstanceFlags::from_bits_truncate(flags as u8))) };
        }
        for k in n..all { if t[k].is_some() { t[k] = None; } }
        tops.push(t);
    }
    e.build_acceleration_structures(bottoms.iter(), tops.iter().map(|t| &**t));
    Ok(())
}
